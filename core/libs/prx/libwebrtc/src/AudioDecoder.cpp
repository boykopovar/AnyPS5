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
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::size_t DeletingDestructorSlot = 1;

void DeleteFrame(void* frame) {
    constexpr const char* message = "AudioDecoder::ParseResult destructor requires a frame with a virtual destructor";
    const void* const* vtable = nullptr;
    if (!GuestPtr<const void* const*>(frame).CopyIn(vtable) || !vtable)
        throw std::invalid_argument(message);
    const void* destructor = nullptr;
    if (!GuestPtr<const void*>(vtable + DeletingDestructorSlot).CopyIn(destructor) || !destructor)
        throw std::invalid_argument(message);
    using Destructor = void(APS5_VABI*)(void*);
    reinterpret_cast<Destructor>(const_cast<void*>(destructor))(frame);
}

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

bool WritableParseResult(WebRtcAudioDecoderParseResult* object) {
    ErrnoGuard guard;
    const GuestArena::HostWrite hostWrite(object, sizeof(*object));
    return hostWrite.Open() && GuestWritable_nid_no_patch(object, sizeof(*object));
}

}

extern "C" {

bool APS5_VABI _ZNK6webrtc12AudioDecoder12HasDecodePlcEv_nid_postfix(const WebRtcAudioDecoder*) {
    return false;
}

std::size_t APS5_VABI _ZN6webrtc12AudioDecoder9DecodePlcEmPs_nid_postfix(WebRtcAudioDecoder*, std::size_t, std::int16_t*) {
    return 0;
}

void APS5_VABI _ZN6webrtc12AudioDecoder11GeneratePlcEmPN3rtc7BufferTIsLb0EEE_nid_postfix(WebRtcAudioDecoder*, std::size_t, WebRtcInt16Buffer*) {}

int APS5_VABI _ZN6webrtc12AudioDecoder9ErrorCodeEv_nid_postfix(WebRtcAudioDecoder*) {
    return 0;
}

void APS5_VABI _ZN6webrtc12AudioDecoder11ParseResultC1EOS1__nid_postfix(WebRtcAudioDecoderParseResult* result, WebRtcAudioDecoderParseResult* other) {
    if (!result)
        throw std::invalid_argument("AudioDecoder::ParseResult move constructor requires a result");
    if (!other)
        throw std::invalid_argument("AudioDecoder::ParseResult move constructor requires a source");
    WebRtcAudioDecoderParseResult source{};
    if (!GuestPtr<WebRtcAudioDecoderParseResult>(other).CopyIn(source))
        throw std::invalid_argument("AudioDecoder::ParseResult move constructor requires a readable source");
    if (!WritableParseResult(other) || !WritableParseResult(result))
        throw std::invalid_argument("AudioDecoder::ParseResult move constructor requires writable objects");
    void* const cleared = nullptr;
    const auto otherFrame = reinterpret_cast<std::uintptr_t>(other) + offsetof(WebRtcAudioDecoderParseResult, frame);
    if (!GuestPtr<void*>(reinterpret_cast<void*>(otherFrame)).CopyOut(cleared) || !GuestPtr<WebRtcAudioDecoderParseResult>(result).CopyOut(source))
        throw std::invalid_argument("AudioDecoder::ParseResult move constructor requires writable objects");
}

void APS5_VABI _ZN6webrtc12AudioDecoder11ParseResultD1Ev_nid_postfix(WebRtcAudioDecoderParseResult* result) {
    if (!result)
        throw std::invalid_argument("AudioDecoder::ParseResult destructor requires a result");
    WebRtcAudioDecoderParseResult host{};
    if (!GuestPtr<WebRtcAudioDecoderParseResult>(result).CopyIn(host))
        throw std::invalid_argument("AudioDecoder::ParseResult destructor requires a readable result");
    if (host.frame)
        DeleteFrame(host.frame);
}

}
