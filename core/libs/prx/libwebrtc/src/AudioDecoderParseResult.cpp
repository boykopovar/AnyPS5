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

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/audio_codecs/audio_decoder.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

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

}

extern "C" {

void APS5_VABI _ZN6webrtc12AudioDecoder11ParseResultC1EjiNSt8__sce_v210unique_ptrINS0_17EncodedAudioFrameENS2_14default_deleteIS4_EEEE_nid_postfix(
    WebRtcAudioDecoderParseResult* result, std::uint32_t timestamp, std::int32_t priority, void** frame) {
    constexpr const char* message = "AudioDecoder::ParseResult constructor requires a writable result and frame";
    const HostAccess resultAccess(result, sizeof(*result), message);
    const HostAccess frameAccess(frame, sizeof(*frame), message);
    void* const owned = *frame;
    *frame = nullptr;
    result->timestamp = timestamp;
    result->priority = priority;
    result->frame = owned;
}

}
