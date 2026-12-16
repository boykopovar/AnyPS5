/* Derived from api/video/video_bitrate_allocation.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2018 The WebRTC project authors. All Rights Reserved.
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

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t SpatialLayers = 5;
constexpr std::size_t TemporalLayers = 4;

struct GuestOptionalBitrate {
    std::uint32_t value;
    std::uint8_t engaged;
};

struct GuestVideoBitrateAllocation {
    std::uint32_t sum;
    GuestOptionalBitrate bitrates[SpatialLayers][TemporalLayers];
    std::uint8_t bandwidthLimited;
};

static_assert(sizeof(GuestOptionalBitrate) == 8);
static_assert(offsetof(GuestVideoBitrateAllocation, bitrates) == 4);
static_assert(offsetof(GuestVideoBitrateAllocation, bandwidthLimited) == 164);
static_assert(sizeof(GuestVideoBitrateAllocation) == 168);

std::uint32_t Bitrate(const GuestOptionalBitrate& bitrate) {
    return bitrate.engaged ? bitrate.value : 0;
}

std::uint32_t SpatialLayerSum(const GuestVideoBitrateAllocation& allocation, std::size_t spatial) {
    std::uint32_t sum = 0;
    for (std::size_t temporal = 0; temporal < TemporalLayers; ++temporal)
        sum += Bitrate(allocation.bitrates[spatial][temporal]);
    return sum;
}

std::string Describe(const GuestVideoBitrateAllocation& allocation) {
    if (allocation.sum == 0)
        return "VideoBitrateAllocation [ [] ]";
    std::string text = "VideoBitrateAllocation [";
    std::uint32_t spatialCumulator = 0;
    for (std::size_t spatial = 0; spatial < SpatialLayers; ++spatial) {
        if (spatialCumulator == allocation.sum)
            break;
        const std::uint32_t layerSum = SpatialLayerSum(allocation, spatial);
        if (layerSum == allocation.sum && spatial == 0) {
            text += " [";
        } else {
            if (spatial > 0)
                text += ",";
            text += "\n  [";
        }
        spatialCumulator += layerSum;
        std::uint32_t temporalCumulator = 0;
        for (std::size_t temporal = 0; temporal < TemporalLayers; ++temporal) {
            if (temporalCumulator == layerSum)
                break;
            if (temporal > 0)
                text += ", ";
            const std::uint32_t bitrate = Bitrate(allocation.bitrates[spatial][temporal]);
            text += std::to_string(bitrate);
            temporalCumulator += bitrate;
        }
        text += "]";
    }
    text += " ]";
    return text;
}

WebRtcGuestString MakeString(const std::string& text) {
    WebRtcGuestString string{};
    string.size = text.size();
    char* data = string.buffer;
    string.capacity = WebRtcGuestStringInlineCapacity;
    if (text.size() > WebRtcGuestStringInlineCapacity) {
        string.capacity = text.size() | WebRtcGuestStringInlineCapacity;
        data = string.pointer = static_cast<char*>(GuestStringStorage::Allocate(string.capacity + 1));
    }
    std::memcpy(data, text.data(), text.size());
    data[text.size()] = '\0';
    return string;
}

}

extern "C" {

WebRtcGuestString* APS5_VABI _ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(
    WebRtcGuestString* result, const void* allocation) {
    if (!result)
        throw std::invalid_argument("VideoBitrateAllocation::ToString requires a result");
    GuestVideoBitrateAllocation fields{};
    if (!allocation || !GuestCopyIn_nid_no_patch(&fields, allocation, sizeof(fields)))
        GuestFault_nid_no_patch(__func__);
    const GuestArena::HostWrite hostWrite(result, sizeof(WebRtcGuestString));
    if (!hostWrite.Open() || !GuestWritable_nid_no_patch(result, sizeof(WebRtcGuestString)))
        throw std::invalid_argument("VideoBitrateAllocation::ToString requires a writable result");
    const WebRtcGuestString string = MakeString(Describe(fields));
    bool copied = false;
    try {
        copied = GuestCopyOut_nid_no_patch(result, &string, sizeof(string));
    } catch (...) {
        if (string.capacity > WebRtcGuestStringInlineCapacity)
            GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
        throw;
    }
    if (!copied) {
        if (string.capacity > WebRtcGuestStringInlineCapacity)
            GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
        throw std::invalid_argument("VideoBitrateAllocation::ToString requires a writable result");
    }
    return result;
}

}
