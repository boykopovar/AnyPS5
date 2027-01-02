/*
 *  Copyright (c) 2012 The WebRTC project authors. All Rights Reserved.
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
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

int BufferDimension(const WebRtcVideoFrameDimensions* frame, std::size_t slot, const char* name) {
    if (!frame)
        throw std::invalid_argument(std::string("VideoFrame::") + name + " requires a frame");
    const void* buffer = nullptr;
    if (!GuestCopyIn_nid_no_patch(&buffer, reinterpret_cast<const unsigned char*>(frame) + offsetof(WebRtcVideoFrameDimensions, buffer), sizeof(buffer)))
        GuestFault_nid_no_patch(name);
    if (!buffer)
        return 0;
    const void* const* vtable = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtable, buffer, sizeof(vtable)))
        GuestFault_nid_no_patch(name);
    if (!vtable)
        throw std::invalid_argument(std::string("VideoFrame::") + name + " requires a buffer virtual function");
    const void* entry = nullptr;
    if (!GuestCopyIn_nid_no_patch(&entry, vtable + slot, sizeof(entry)))
        GuestFault_nid_no_patch(name);
    if (!entry)
        throw std::invalid_argument(std::string("VideoFrame::") + name + " requires a buffer virtual function");
    using Dimension = int(APS5_VABI*)(const void*);
    return reinterpret_cast<Dimension>(const_cast<void*>(entry))(buffer);
}

}

extern "C" {

int APS5_VABI _ZNK6webrtc10VideoFrame5widthEv_nid_postfix(const WebRtcVideoFrameDimensions* frame) {
    return BufferDimension(frame, 5, "width");
}

int APS5_VABI _ZNK6webrtc10VideoFrame6heightEv_nid_postfix(const WebRtcVideoFrameDimensions* frame) {
    return BufferDimension(frame, 6, "height");
}

}
