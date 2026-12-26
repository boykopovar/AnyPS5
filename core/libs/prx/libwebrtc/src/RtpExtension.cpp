/* Derived from api/rtp_parameters.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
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
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>

namespace {

constexpr std::uint64_t GuestStringInlineCapacity = 15;
constexpr std::uint64_t GuestStringLargeAllocation = 0x1000;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

void ReleaseGuestString(const WebRtcGuestString& string) {
    if (string.capacity <= GuestStringInlineCapacity)
        return;
    void* storage = string.pointer;
    if (!storage)
        throw std::invalid_argument("RtpExtension destructor requires a valid heap URI");
    if (string.capacity + 1 >= GuestStringLargeAllocation) {
        void* raw = nullptr;
        ErrnoGuard guard;
        if (!GuestPtr<void* const>(static_cast<void* const*>(storage) - 1).CopyIn(raw))
            throw std::invalid_argument("RtpExtension destructor requires a valid large URI header");
        storage = raw;
    }
    _ZdlPv_nid_postfix(storage);
}

void CopyUri(char* destination, const char* uri, std::size_t size, const char* function) {
    if (size != 0 && (!uri || !GuestReadable_nid_no_patch(uri, size)))
        GuestFault_nid_no_patch(function);
    std::array<char, GuestStringLargeAllocation> chunk{};
    for (std::size_t offset = 0; offset < size; offset += chunk.size()) {
        const std::size_t count = std::min(chunk.size(), size - offset);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), uri + offset, count))
            GuestFault_nid_no_patch(function);
        std::memcpy(destination + offset, chunk.data(), count);
    }
    destination[size] = '\0';
}

}

extern "C" {

void APS5_VABI _ZN6webrtc12RtpExtensionC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(WebRtcRtpExtension* extension, const char* uri, std::size_t uriSize, std::int32_t id) {
    if (!extension)
        GuestFault_nid_no_patch(__func__);
    {
        const GuestArena::HostWrite hostWrite(extension, sizeof(*extension));
        if (!hostWrite.Open() || !GuestWritable_nid_no_patch(extension, sizeof(*extension)))
            GuestFault_nid_no_patch(__func__);
    }
    WebRtcRtpExtension host{};
    host.uri.size = uriSize;
    host.uri.capacity = uriSize <= GuestStringInlineCapacity ? GuestStringInlineCapacity : uriSize | GuestStringInlineCapacity;
    char* data = host.uri.buffer;
    if (host.uri.capacity > GuestStringInlineCapacity)
        data = host.uri.pointer = static_cast<char*>(GuestStringStorage::Allocate(host.uri.capacity + 1));
    try {
        CopyUri(data, uri, uriSize, __func__);
    } catch (...) {
        ReleaseGuestString(host.uri);
        throw;
    }
    host.id = id;
    host.encrypt = false;
    if (!GuestCopyOut_nid_no_patch(extension, &host, sizeof(host))) {
        ReleaseGuestString(host.uri);
        GuestFault_nid_no_patch(__func__);
    }
}

void APS5_VABI _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(WebRtcRtpExtension* extension) {
    if (!extension)
        throw std::invalid_argument("RtpExtension destructor requires an extension");
    WebRtcRtpExtension host{};
    {
        ErrnoGuard guard;
        if (!GuestWritable_nid_no_patch(extension, sizeof(*extension)) ||
            !GuestPtr<const WebRtcRtpExtension>(extension).CopyIn(host))
            throw std::invalid_argument("RtpExtension destructor requires a writable extension");
    }
    ReleaseGuestString(host.uri);
}

}
