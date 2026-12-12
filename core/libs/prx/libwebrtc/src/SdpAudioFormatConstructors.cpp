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

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/audio_codecs/audio_format.cc */

#include "prx/libwebrtc/src/SdpFormatStorage.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

using namespace WebRtcSdpStorage;

struct KeptErrno {
    int value;
    ~KeptErrno() { errno = value; }
};

void* NonNull(void* address, const char* message) {
    if (!address)
        throw std::invalid_argument(message);
    return address;
}

class HostAccess {
public:
    HostAccess(void* address, std::size_t bytes, const char* message) : kept{errno}, guard(NonNull(address, message), bytes) {
        const bool writable = guard.Open() && GuestWritable_nid_no_patch(address, bytes);
        errno = kept.value;
        if (!writable)
            throw std::invalid_argument(message);
    }
    ~HostAccess() { kept.value = errno; }
    HostAccess(const HostAccess&) = delete;
    HostAccess& operator=(const HostAccess&) = delete;

private:
    KeptErrno kept;
    GuestArena::HostWrite guard;
};

bool Overlaps(const void* first, std::size_t firstBytes, const void* second, std::size_t secondBytes) {
    const auto begin = reinterpret_cast<std::uintptr_t>(first);
    const auto otherBegin = reinterpret_cast<std::uintptr_t>(second);
    return begin < otherBegin + secondBytes && otherBegin < begin + firstBytes;
}

void CopyView(WebRtcStringView view, WebRtcGuestString& destination, const char* message) {
    if (view.size > 0)
        ProbeReadableChunks(view.data, view.size, message);
    InitStringEmpty(destination);
    if (view.size <= WebRtcGuestStringInlineCapacity) {
        if (view.size > 0)
            std::memcpy(destination.buffer, view.data, view.size);
        destination.buffer[view.size] = '\0';
        destination.size = view.size;
        return;
    }
    const std::size_t capacity = view.size | WebRtcGuestStringInlineCapacity;
    if (capacity > std::numeric_limits<std::size_t>::max() - 1)
        throw std::bad_alloc();
    auto* data = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
    std::memcpy(data, view.data, view.size);
    data[view.size] = '\0';
    destination.pointer = data;
    destination.size = view.size;
    destination.capacity = capacity;
}

void Finish(WebRtcSdpAudioFormat* format, StringGuard& name, std::int32_t clockrateHz, std::uint64_t numChannels, const WebRtcStringMap& parameters) {
    format->name = name.value;
    name.active = false;
    format->clockrateHz = clockrateHz;
    format->numChannels = numChannels;
    format->parameters = parameters;
    if (format->parameters.size == 0)
        format->parameters.beginNode = EndNode(format->parameters);
    else
        format->parameters.root->links.parent = EndNode(format->parameters);
}

}

extern "C" {

void APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEim_nid_postfix(
    WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels) {
    constexpr const char* message = "SdpAudioFormat constructor requires a writable format and a readable name";
    const HostAccess formatAccess(format, sizeof(*format), message);
    StringGuard nameGuard;
    CopyView(name, nameGuard.value, message);
    nameGuard.active = true;
    Finish(format, nameGuard, clockrateHz, numChannels, WebRtcStringMap{nullptr, nullptr, 0});
}

void APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimRKNS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(
    WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels, const WebRtcStringMap* parameters) {
    constexpr const char* message = "SdpAudioFormat constructor requires a writable format, a readable name and valid parameters";
    const HostAccess formatAccess(format, sizeof(*format), message);
    WebRtcStringMap snapshot{};
    CopyInChecked(&snapshot, parameters, sizeof(snapshot), message);
    if (Overlaps(format, sizeof(*format), parameters, sizeof(*parameters)))
        throw std::invalid_argument(message);
    std::vector<WebRtcStringMapNode*> nodes;
    ValidateMapNodes(*parameters, message, nodes);
    for (const WebRtcStringMapNode* node : nodes)
        if (Overlaps(format, sizeof(*format), node, sizeof(*node)))
            throw std::invalid_argument(message);
    StringGuard nameGuard;
    CopyView(name, nameGuard.value, message);
    nameGuard.active = true;
    WebRtcStringMap cloned{};
    CloneMap(snapshot, EndNode(*parameters), cloned, message);
    Finish(format, nameGuard, clockrateHz, numChannels, cloned);
}

void APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimONS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(
    WebRtcSdpAudioFormat* format, WebRtcStringView name, std::int32_t clockrateHz, std::uint64_t numChannels, WebRtcStringMap* parameters) {
    constexpr const char* message = "SdpAudioFormat constructor requires a writable format, a readable name and valid parameters";
    const HostAccess formatAccess(format, sizeof(*format), message);
    const HostAccess parametersAccess(parameters, sizeof(*parameters), message);
    if (Overlaps(format, sizeof(*format), parameters, sizeof(*parameters)))
        throw std::invalid_argument(message);
    std::vector<WebRtcStringMapNode*> nodes;
    ValidateMapNodes(*parameters, message, nodes);
    for (const WebRtcStringMapNode* node : nodes)
        if (Overlaps(format, sizeof(*format), node, sizeof(*node)))
            throw std::invalid_argument(message);
    std::optional<HostAccess> rootAccess;
    if (parameters->size != 0)
        rootAccess.emplace(&parameters->root->links.parent, sizeof(parameters->root->links.parent), message);
    StringGuard nameGuard;
    CopyView(name, nameGuard.value, message);
    nameGuard.active = true;
    if (parameters->size == 0) {
        Finish(format, nameGuard, clockrateHz, numChannels, WebRtcStringMap{nullptr, nullptr, 0});
        return;
    }
    Finish(format, nameGuard, clockrateHz, numChannels, *parameters);
    parameters->beginNode = EndNode(*parameters);
    parameters->root = nullptr;
    parameters->size = 0;
}

}
