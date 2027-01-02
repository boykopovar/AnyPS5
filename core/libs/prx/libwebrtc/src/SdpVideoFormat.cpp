/* Derived from api/video_codecs/sdp_video_format.cc and api/video_codecs/sdp_video_format.h@8d78f5de6c27b2c793039989ea381f1428fb0100 */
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
#include "prx/libwebrtc/src/SdpFormatStorage.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/libc.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace WebRtcSdpStorage;

namespace {

void Construct(WebRtcSdpVideoFormat* format, const WebRtcGuestString& name, const WebRtcStringMap& parameters,
               const WebRtcStringMapNode* parametersEnd, const WebRtcScalabilityModeVector& scalabilityModes, const char* message) {
    ValidateString(name, message);
    ValidateModes(scalabilityModes, message);

    StringGuard nameGuard;
    CopyString(name, nameGuard.value, message);
    nameGuard.active = true;

    WebRtcStringMap clonedMap{};
    CloneMap(parameters, parametersEnd, clonedMap, message);

    const bool hasModes = ModeCount(scalabilityModes) != 0;
    WebRtcScalabilityModeVector modes{};
    if (hasModes) {
        try {
            CopyModes(scalabilityModes, modes);
        } catch (...) {
            std::vector<WebRtcStringMapNode*> nodes;
            ValidateMapNodes(clonedMap, message, nodes);
            DestroyMapNodes(nodes, clonedMap);
            throw;
        }
    }

    WebRtcStringMap outputParameters = clonedMap;
    if (outputParameters.size == 0) {
        outputParameters.beginNode = EndNode(format->parameters);
    } else {
        WebRtcStringMapNode* parent = EndNode(format->parameters);
        CopyOutChecked(&outputParameters.root->links.parent, &parent, sizeof(parent), message);
    }
    CopyOutChecked(&format->name, &nameGuard.value, sizeof(format->name), message);
    nameGuard.active = false;
    CopyOutChecked(&format->parameters, &outputParameters, sizeof(format->parameters), message);
    if (hasModes) {
        CopyOutChecked(&format->scalabilityModes, &modes, sizeof(format->scalabilityModes), message);
    } else {
        const std::uint64_t zero = 0;
        CopyOutChecked(&format->scalabilityModes.sizeAndIsAllocated, &zero, sizeof(zero), message);
    }
}

}

extern "C" {

void APS5_VABI _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(
    WebRtcSdpVideoFormat* format, const WebRtcGuestString* name, const WebRtcStringMap* parameters, const WebRtcScalabilityModeVector* scalabilityModes) {
    constexpr const char* message = "SdpVideoFormat constructor requires valid objects";
    RequireWritable(format, sizeof(*format), message);
    WebRtcGuestString nameSnapshot{};
    CopyInChecked(&nameSnapshot, name, sizeof(nameSnapshot), message);
    WebRtcStringMap parametersSnapshot{};
    CopyInChecked(&parametersSnapshot, parameters, sizeof(parametersSnapshot), message);
    WebRtcScalabilityModeVector modesSnapshot{};
    CopyInChecked(&modesSnapshot, scalabilityModes, sizeof(modesSnapshot), message);
    Construct(format, nameSnapshot, parametersSnapshot, EndNode(*parameters), modesSnapshot, message);
}

void APS5_VABI _ZN6webrtc14SdpVideoFormatC1ERKS0__nid_postfix(WebRtcSdpVideoFormat* format, const WebRtcSdpVideoFormat* other) {
    constexpr const char* message = "SdpVideoFormat copy constructor requires valid objects";
    RequireWritable(format, sizeof(*format), message);
    WebRtcSdpVideoFormat snapshot{};
    CopyInChecked(&snapshot, other, sizeof(snapshot), message);
    Construct(format, snapshot.name, snapshot.parameters, EndNode(other->parameters), snapshot.scalabilityModes, message);
}

void APS5_VABI _ZN6webrtc14SdpVideoFormatC1EOS0__nid_postfix(WebRtcSdpVideoFormat* format, WebRtcSdpVideoFormat* other) {
    constexpr const char* message = "SdpVideoFormat move constructor requires valid objects";
    RequireWritable(format, sizeof(*format), message);
    RequireWritable(other, sizeof(*other), message);
    if (format == other)
        throw std::invalid_argument(message);

    WebRtcSdpVideoFormat otherSnapshot{};
    CopyInChecked(&otherSnapshot, other, sizeof(otherSnapshot), message);
    ValidateString(otherSnapshot.name, message);
    VisitMapNodes(otherSnapshot.parameters, EndNode(other->parameters), message,
                  [](WebRtcStringMapNode*, const WebRtcStringMapNode&, std::size_t, bool) {});
    ValidateModes(otherSnapshot.scalabilityModes, message);

    WebRtcGuestString dstName{};
    MoveString(dstName, otherSnapshot.name);
    WebRtcStringMap dstParams{};
    if (otherSnapshot.parameters.size == 0) {
        dstParams.beginNode = EndNode(format->parameters);
        dstParams.root = nullptr;
        dstParams.size = 0;
    } else {
        dstParams.beginNode = otherSnapshot.parameters.beginNode;
        dstParams.root = otherSnapshot.parameters.root;
        dstParams.size = otherSnapshot.parameters.size;
        WebRtcStringMapNode* parent = EndNode(format->parameters);
        CopyOutChecked(&dstParams.root->links.parent, &parent, sizeof(parent), message);
        otherSnapshot.parameters.beginNode = EndNode(other->parameters);
        otherSnapshot.parameters.root = nullptr;
        otherSnapshot.parameters.size = 0;
    }
    const std::uint64_t zero = 0;
    CopyOutChecked(&format->name, &dstName, sizeof(format->name), message);
    CopyOutChecked(&format->parameters, &dstParams, sizeof(format->parameters), message);
    CopyOutChecked(&format->scalabilityModes, &otherSnapshot.scalabilityModes, sizeof(format->scalabilityModes), message);
    CopyOutChecked(&other->name, &otherSnapshot.name, sizeof(other->name), message);
    CopyOutChecked(&other->parameters, &otherSnapshot.parameters, sizeof(other->parameters), message);
    CopyOutChecked(&other->scalabilityModes.sizeAndIsAllocated, &zero, sizeof(zero), message);
}

void APS5_VABI _ZN6webrtc14SdpVideoFormatD1Ev_nid_postfix(WebRtcSdpVideoFormat* format) {
    constexpr const char* message = "SdpVideoFormat destructor requires a valid object";
    RequireWritable(format, sizeof(*format), message);
    WebRtcSdpVideoFormat snapshot{};
    CopyInChecked(&snapshot, format, sizeof(snapshot), message);
    std::vector<WebRtcStringMapNode*> nodes;
    ValidateString(snapshot.name, message);
    VisitMapNodes(snapshot.parameters, EndNode(format->parameters), message,
                  [&](WebRtcStringMapNode* address, const WebRtcStringMapNode&, std::size_t, bool) {
                      nodes.push_back(address);
                  });
    ValidateModes(snapshot.scalabilityModes, message);
    if (ModesAllocated(snapshot.scalabilityModes)) {
        GuestStringStorage::Deallocate(snapshot.scalabilityModes.allocated.data, snapshot.scalabilityModes.allocated.capacity);
        const std::uint64_t zero = 0;
        CopyOutChecked(&format->scalabilityModes.sizeAndIsAllocated, &zero, sizeof(zero), message);
    }
    DestroyMapNodes(nodes, snapshot.parameters);
    snapshot.parameters.beginNode = EndNode(format->parameters);
    CopyOutChecked(&format->parameters, &snapshot.parameters, sizeof(format->parameters), message);
    ReleaseString(snapshot.name);
    CopyOutChecked(&format->name, &snapshot.name, sizeof(format->name), message);
}

}
