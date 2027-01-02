/*
 *  Copyright 2017 The WebRTC Project Authors. All rights reserved.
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

#include "prx/libwebrtc/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <string>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

namespace {

std::string GuestStringView(const char* data, std::size_t size, const char* function) {
    const auto start = reinterpret_cast<std::uintptr_t>(data);
    if (size != 0 && (start == 0 || size > UINTPTR_MAX - start)) GuestFault_nid_no_patch(function);
    std::string text;
    std::array<char, 4096> chunk;
    for (std::size_t offset = 0; offset < size;) {
        const std::size_t count = std::min(size - offset, chunk.size());
        if (!GuestCopyIn_nid_no_patch(chunk.data(), data + offset, count)) GuestFault_nid_no_patch(function);
        text.append(chunk.data(), count);
        offset += count;
    }
    return text;
}

}

extern "C" {

WebRtcOptionalInt64 APS5_VABI _ZN3rtc25string_to_number_internal11ParseSignedENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(const char* data, std::size_t size, int base) {
    if (size == 0) return {};
    const std::string text = GuestStringView(data, size, "rtc::string_to_number_internal::ParseSigned");
    if ((text[0] < '0' || text[0] > '9') && text[0] != '-') return {};
    char* end = nullptr;
    *__error_nid_postfix() = 0;
    const long long value = strtoll_nid_postfix(text.c_str(), &end, base);
    if (end != text.c_str() + text.size() || *__error_nid_postfix() != 0) return {};
    return {value, true};
}

WebRtcOptionalFloat APS5_VABI _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(const char* data, std::size_t size) {
    if (size == 0) return {};
    const std::string text = GuestStringView(data, size, "rtc::string_to_number_internal::ParseFloatingPoint<float>");
    if (text[0] == '\0') return {};
    char* end = nullptr;
    *__error_nid_postfix() = 0;
    const float value = strtof_nid_postfix(text.c_str(), &end);
    if (end != text.c_str() + text.size() || *__error_nid_postfix() != 0) return {};
    WebRtcOptionalFloat result {};
    result.storage.value = value;
    result.engaged = true;
    return result;
}

}
