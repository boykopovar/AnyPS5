/*
 * Copyright (c) 2012 The WebRTC project authors. All Rights Reserved.
 *
 * Use of this source code is governed by a BSD-style license
 * that can be found in the LICENSE file in the root of the source
 * tree. An additional intellectual property rights grant can be found
 * in the file PATENTS. All contributing project authors may
 * be found in the AUTHORS file in the root of the source tree.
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
#include "prx/libc/include/GuestArena.hpp"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

WebRtcAudioDeviceBuffer* RequireBuffer(WebRtcAudioDeviceBuffer* buffer, const char* function) {
    if (!buffer)
        throw std::invalid_argument(std::string(function) + " requires an AudioDeviceBuffer");
    return buffer;
}

template<typename TValue>
TValue ReadField(const TValue* field, const char* function) {
    TValue value{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, field, sizeof(value));
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + " requires a readable AudioDeviceBuffer");
    return value;
}

template<typename TValue>
void WriteField(TValue* field, const TValue& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(field, &value, sizeof(value));
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + " requires a writable AudioDeviceBuffer");
}

template<typename TValue>
void StoreAtomicField(TValue* field, TValue value, const char* function) {
    const int savedErrno = errno;
    GuestArena::HostWrite access(field, sizeof(*field));
    const bool ok = access.Open() && GuestWritable_nid_no_patch(field, sizeof(*field));
    if (ok) std::atomic_ref<TValue>(*field).store(value);
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + " requires a writable AudioDeviceBuffer");
}

}

extern "C" {

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(WebRtcAudioDeviceBuffer* buffer, std::uint32_t sampleRateHz) {
    constexpr const char* function = "AudioDeviceBuffer::SetRecordingSampleRate";
    StoreAtomicField(&RequireBuffer(buffer, function)->recordingSampleRate, sampleRateHz, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(WebRtcAudioDeviceBuffer* buffer, std::uint32_t sampleRateHz) {
    constexpr const char* function = "AudioDeviceBuffer::SetPlayoutSampleRate";
    StoreAtomicField(&RequireBuffer(buffer, function)->playoutSampleRate, sampleRateHz, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(WebRtcAudioDeviceBuffer* buffer, std::uint64_t channels) {
    constexpr const char* function = "AudioDeviceBuffer::SetRecordingChannels";
    StoreAtomicField(&RequireBuffer(buffer, function)->recordingChannels, channels, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(WebRtcAudioDeviceBuffer* buffer, std::uint64_t channels) {
    constexpr const char* function = "AudioDeviceBuffer::SetPlayoutChannels";
    StoreAtomicField(&RequireBuffer(buffer, function)->playoutChannels, channels, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(WebRtcAudioDeviceBuffer* buffer, WebRtcAudioTransport* callback) {
    constexpr const char* function = "AudioDeviceBuffer::RegisterAudioCallback";
    WebRtcAudioDeviceBuffer* device = RequireBuffer(buffer, function);
    if (ReadField(&device->playing, function) || ReadField(&device->recording, function))
        return -1;
    WriteField(&device->audioTransportCallback, callback, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(WebRtcAudioDeviceBuffer* buffer) {
    constexpr const char* function = "AudioDeviceBuffer::StartPlayout";
    WebRtcAudioDeviceBuffer* device = RequireBuffer(buffer, function);
    if (ReadField(&device->playing, function))
        return 0;
    WriteField(&device->playing, true, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(WebRtcAudioDeviceBuffer* buffer) {
    constexpr const char* function = "AudioDeviceBuffer::StopPlayout";
    WebRtcAudioDeviceBuffer* device = RequireBuffer(buffer, function);
    if (!ReadField(&device->playing, function))
        return 0;
    WriteField(&device->playing, false, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(WebRtcAudioDeviceBuffer* buffer) {
    constexpr const char* function = "AudioDeviceBuffer::StartRecording";
    WebRtcAudioDeviceBuffer* device = RequireBuffer(buffer, function);
    if (ReadField(&device->recording, function))
        return 0;
    WriteField(&device->recording, true, function);
    return 0;
}

std::int32_t APS5_VABI _ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(WebRtcAudioDeviceBuffer* buffer) {
    constexpr const char* function = "AudioDeviceBuffer::StopRecording";
    WebRtcAudioDeviceBuffer* device = RequireBuffer(buffer, function);
    if (!ReadField(&device->recording, function))
        return 0;
    WriteField(&device->recording, false, function);
    return 0;
}

}
