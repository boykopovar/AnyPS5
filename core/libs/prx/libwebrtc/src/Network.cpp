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

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>

namespace {

constexpr std::size_t GuestChunk = 4096;
constexpr std::int32_t AdapterTypeUnknown = 0;
constexpr std::int32_t NetworkPreferenceNeutral = 0;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

WebRtcSigslotSignal* Signal(WebRtcNetwork* network, std::size_t offset) {
    return reinterpret_cast<WebRtcSigslotSignal*>(reinterpret_cast<std::uintptr_t>(network) + offset);
}

bool ResolveAllocation(const void* storage, std::size_t bytes, const void*& base) {
    if (!storage) {
        base = nullptr;
        return bytes == 0;
    }
    if (bytes < GuestStringStorage::LargeAllocation) {
        base = storage;
        return true;
    }
    if (reinterpret_cast<std::uintptr_t>(storage) < sizeof(void*))
        return false;
    void* allocation = nullptr;
    if (!GuestPtr<void* const>(static_cast<void* const*>(storage) - 1).CopyIn(allocation) || !allocation)
        return false;
    base = allocation;
    return true;
}

bool ResolveString(const WebRtcGuestString& string, const void*& base) {
    base = nullptr;
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity)
        return false;
    if (string.capacity == WebRtcGuestStringInlineCapacity)
        return true;
    if (!string.pointer || string.capacity == std::numeric_limits<std::uint64_t>::max())
        return false;
    return ResolveAllocation(string.pointer, static_cast<std::size_t>(string.capacity) + 1, base);
}

void Release(const WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
}

struct StringGuard {
    WebRtcGuestString value{};

    StringGuard() { value.capacity = WebRtcGuestStringInlineCapacity; }
    ~StringGuard() { Release(value); }
    StringGuard(const StringGuard&) = delete;
    StringGuard& operator=(const StringGuard&) = delete;

    void Disarm() { value.capacity = WebRtcGuestStringInlineCapacity; }
};

void CopyGuestTextOut(char* destination, const void* source, std::size_t totalBytes, const char* message) {
    const auto sourceStart = reinterpret_cast<std::uintptr_t>(source);
    const auto destStart = reinterpret_cast<std::uintptr_t>(destination);
    std::array<char, GuestChunk> chunk{};
    for (std::size_t offset = 0; offset < totalBytes;) {
        const std::size_t count = std::min(totalBytes - offset, chunk.size());
        if (!GuestBytes(reinterpret_cast<const void*>(sourceStart + offset)).CopyIn(chunk.data(), count) ||
            !GuestBytes(reinterpret_cast<void*>(destStart + offset)).CopyOut(chunk.data(), count))
            throw std::invalid_argument(message);
        offset += count;
    }
    const char terminator = '\0';
    if (!GuestBytes(reinterpret_cast<void*>(destStart + totalBytes)).CopyOut(&terminator, 1))
        throw std::invalid_argument(message);
}

void CopyView(WebRtcStringView view, StringGuard& guard, const char* message) {
    if (view.size == 0) return;
    const auto source = reinterpret_cast<std::uintptr_t>(view.data);
    if (!view.data || view.size - 1 > std::numeric_limits<std::uintptr_t>::max() - source)
        throw std::invalid_argument(message);
    if (view.size <= WebRtcGuestStringInlineCapacity) {
        if (!GuestBytes(view.data).CopyIn(guard.value.buffer, view.size))
            throw std::invalid_argument(message);
        guard.value.buffer[view.size] = '\0';
        guard.value.size = view.size;
        return;
    }
    const std::size_t capacity = view.size | WebRtcGuestStringInlineCapacity;
    if (capacity == std::numeric_limits<std::size_t>::max())
        throw std::bad_alloc();
    auto* data = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
    if (!data) throw std::bad_alloc();
    guard.value.pointer = data;
    guard.value.size = view.size;
    guard.value.capacity = capacity;
    CopyGuestTextOut(data, view.data, view.size, message);
}

bool ResolveAddresses(const WebRtcNetwork& network, const void*& base) {
    base = nullptr;
    const auto begin = reinterpret_cast<std::uintptr_t>(network.ipsBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(network.ipsEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(network.ipsCapacity);
    if (!begin)
        return !end && !capacity;
    if (begin > end || end > capacity || (end - begin) % sizeof(WebRtcInterfaceAddress) != 0 ||
        (capacity - begin) % sizeof(WebRtcInterfaceAddress) != 0)
        return false;
    return ResolveAllocation(network.ipsBegin, capacity - begin, base);
}

bool HasDuplicateAllocation(const WebRtcNetwork* network, const WebRtcNetworkAllocations& allocations) {
    const std::array<const void*, 4> items{allocations.addresses, allocations.key, allocations.description, allocations.name};
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (!items[i])
            continue;
        if (items[i] == network)
            return true;
        for (std::size_t j = i + 1; j < items.size(); ++j) {
            if (items[i] == items[j])
                return true;
        }
    }
    return false;
}

WebRtcNetworkAllocations ValidateNetwork(WebRtcNetwork* network, WebRtcNetwork& image) {
    if (!network)
        throw std::invalid_argument("rtc::Network::~Network requires a network");
    if (!GuestPtr<const WebRtcNetwork>(network).CopyIn(image))
        throw std::invalid_argument("rtc::Network::~Network requires a readable network");
    WebRtcNetworkAllocations allocations{};
    if (!ResolveAddresses(image, allocations.addresses) ||
        !ResolveString(image.key, allocations.key) ||
        !ResolveString(image.description, allocations.description) ||
        !ResolveString(image.name, allocations.name) ||
        HasDuplicateAllocation(network, allocations))
        throw std::invalid_argument("rtc::Network::~Network requires a well-formed network");
    WebRtcSigslotCheckSignal(Signal(network, offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)));
    WebRtcSigslotCheckSignal(Signal(network, offsetof(WebRtcNetwork, signalTypeChanged)));
    return allocations;
}

std::size_t AddressBytes(const WebRtcNetwork& network) {
    return reinterpret_cast<std::uintptr_t>(network.ipsCapacity) - reinterpret_cast<std::uintptr_t>(network.ipsBegin);
}

}

extern "C" {

void APS5_VABI _ZN3rtc7NetworkC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEES5_RKNS_9IPAddressEiNS_11AdapterTypeE_nid_postfix(
    WebRtcNetwork* network, WebRtcStringView name, WebRtcStringView description, const WebRtcIpAddress* prefix, std::int32_t prefixLength, std::int32_t type) {
    constexpr const char* message = "rtc::Network::Network requires valid network, name, description and prefix";
    const ErrnoGuard errnoGuard;
    if (!network || !GuestWritable_nid_no_patch(network, sizeof(WebRtcNetwork)))
        throw std::invalid_argument(message);
    WebRtcIpAddress prefixValue{};
    if (!prefix || !GuestPtr<const WebRtcIpAddress>(prefix).CopyIn(prefixValue))
        throw std::invalid_argument(message);

    StringGuard nameGuard;
    CopyView(name, nameGuard, message);
    StringGuard descriptionGuard;
    CopyView(description, descriptionGuard, message);
    StringGuard keyGuard;
    _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(
        &keyGuard.value, WebRtcGuestStringData(nameGuard.value), nameGuard.value.size, &prefixValue, prefixLength);

    WebRtcNetwork image{};
    image.signalTypeChanged = WebRtcSigslotEmptySignal(Signal(network, offsetof(WebRtcNetwork, signalTypeChanged)));
    image.signalNetworkPreferenceChanged = WebRtcSigslotEmptySignal(Signal(network, offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)));
    image.name = nameGuard.value;
    image.description = descriptionGuard.value;
    image.prefix.family = prefixValue.family;
    image.prefix.address = prefixValue.address;
    image.prefixLength = prefixLength;
    image.key = keyGuard.value;
    image.type = type;
    image.underlyingTypeForVpn = AdapterTypeUnknown;
    image.active = true;
    image.networkPreference = NetworkPreferenceNeutral;

    if (!GuestPtr<WebRtcNetwork>(network).CopyOut(image))
        throw std::invalid_argument(message);
    keyGuard.Disarm();
    descriptionGuard.Disarm();
    nameGuard.Disarm();
}

void APS5_VABI _ZN3rtc7NetworkD1Ev_nid_postfix(WebRtcNetwork* network) {
    WebRtcNetwork image{};
    ValidateNetwork(network, image);
    GuestStringStorage::Deallocate(image.ipsBegin, AddressBytes(image));
    Release(image.key);
    Release(image.description);
    Release(image.name);
    WebRtcSigslotDestroySignal(Signal(network, offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)));
    WebRtcSigslotDestroySignal(Signal(network, offsetof(WebRtcNetwork, signalTypeChanged)));
}

}

WebRtcNetworkAllocations WebRtcNetworkValidate(WebRtcNetwork* network) {
    WebRtcNetwork image{};
    return ValidateNetwork(network, image);
}
