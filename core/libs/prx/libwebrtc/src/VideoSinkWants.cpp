/*
 *  Copyright (c) 2017 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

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
Copyright (c) 2011, The WebRTC project authors. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

  * Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in
    the documentation and/or other materials provided with the
    distribution.

  * Neither the name of Google nor the names of its contributors may
    be used to endorse or promote products derived from this software
    without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/libc.hpp"

#include <limits>
#include <stdexcept>

extern "C" {

void APS5_VABI _ZN3rtc14VideoSinkWantsC1Ev_nid_postfix(WebRtcVideoSinkWants* wants) {
    if (!wants) throw std::invalid_argument("VideoSinkWants requires an object");
    WebRtcVideoSinkWants local{};
    local.rotationApplied = false;
    local.blackFrames = false;
    local.maxPixelCount = std::numeric_limits<std::int32_t>::max();
    local.hasTargetPixelCount = false;
    local.maxFramerateFps = std::numeric_limits<std::int32_t>::max();
    local.resolutionAlignment = 1;
    local.resolutionsBegin = nullptr;
    local.resolutionsEnd = nullptr;
    local.resolutionsCapacity = nullptr;
    local.hasRequestedResolution = false;
    local.isActive = false;
    local.hasAggregates = false;
    if (!GuestCopyOut_nid_no_patch(wants, &local, sizeof(local)))
        GuestFault_nid_no_patch("libwebrtc: unwritable VideoSinkWants");
}

void APS5_VABI _ZN3rtc14VideoSinkWantsC1ERKS0__nid_postfix(WebRtcVideoSinkWants* wants, const WebRtcVideoSinkWants* other) {
    if (!wants || !other || wants == other) throw std::invalid_argument("VideoSinkWants copy requires distinct objects");
    WebRtcVideoSinkWants src{};
    if (!GuestCopyIn_nid_no_patch(&src, other, sizeof(src)))
        GuestFault_nid_no_patch("libwebrtc: unreadable VideoSinkWants");
    const auto begin = reinterpret_cast<std::uintptr_t>(src.resolutionsBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(src.resolutionsEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(src.resolutionsCapacity);
    if (end < begin || capacity < end || (!begin && capacity) ||
        begin % alignof(WebRtcVideoSinkFrameSize) || (end - begin) % sizeof(WebRtcVideoSinkFrameSize) ||
        (capacity - begin) % sizeof(WebRtcVideoSinkFrameSize))
        throw std::invalid_argument("VideoSinkWants requires a valid resolutions vector");
    const auto count = (end - begin) / sizeof(WebRtcVideoSinkFrameSize);
    auto* resolutions = count ? static_cast<WebRtcVideoSinkFrameSize*>(_Znwm_nid_postfix(end - begin)) : nullptr;
    if (count && !GuestCopyIn_nid_no_patch(resolutions, src.resolutionsBegin, end - begin)) {
        _ZdlPv_nid_postfix(resolutions);
        GuestFault_nid_no_patch("libwebrtc: unreadable VideoSinkWants resolutions");
    }
    WebRtcVideoSinkWants local{};
    local.rotationApplied = src.rotationApplied;
    local.blackFrames = src.blackFrames;
    local.maxPixelCount = src.maxPixelCount;
    local.hasTargetPixelCount = src.hasTargetPixelCount;
    if (src.hasTargetPixelCount) local.targetPixelCount = src.targetPixelCount;
    local.maxFramerateFps = src.maxFramerateFps;
    local.resolutionAlignment = src.resolutionAlignment;
    local.resolutionsBegin = resolutions;
    local.resolutionsEnd = count ? resolutions + count : nullptr;
    local.resolutionsCapacity = local.resolutionsEnd;
    local.hasRequestedResolution = src.hasRequestedResolution;
    if (src.hasRequestedResolution) local.requestedResolution = src.requestedResolution;
    local.isActive = src.isActive;
    local.hasAggregates = src.hasAggregates;
    if (src.hasAggregates) local.anyActiveWithoutRequestedResolution = src.anyActiveWithoutRequestedResolution;
    if (!GuestCopyOut_nid_no_patch(wants, &local, sizeof(local))) {
        _ZdlPv_nid_postfix(resolutions);
        GuestFault_nid_no_patch("libwebrtc: unwritable VideoSinkWants");
    }
}

void APS5_VABI _ZN3rtc14VideoSinkWantsD1Ev_nid_postfix(WebRtcVideoSinkWants* wants) {
    if (!wants) throw std::invalid_argument("VideoSinkWants destructor requires an object");
    WebRtcVideoSinkFrameSize* resolutionsBegin = nullptr;
    if (!GuestCopyIn_nid_no_patch(&resolutionsBegin, &wants->resolutionsBegin, sizeof(resolutionsBegin)))
        GuestFault_nid_no_patch("libwebrtc: unreadable VideoSinkWants");
    _ZdlPv_nid_postfix(resolutionsBegin);
}

}
