/* Derived from rtc_base/string_encode.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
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
#include "prx/libwebrtc/include/ModuleStorage.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char* InvalidVector = "rtc::tokenize requires a valid string vector";

bool Writable(void* address, std::size_t size) {
    const GuestArena::HostWrite hostWrite(address, size);
    return hostWrite.Open() && GuestWritable_nid_no_patch(address, size);
}

bool ProbeReadable(const void* source, std::size_t size) {
    try {
        return GuestReadable_nid_no_patch(source, size);
    } catch (...) {
        return false;
    }
}

WebRtcGuestString MakeString(std::string_view text) {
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

void ReleaseString(const WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
}

struct BuiltStrings {
    std::vector<WebRtcGuestString> strings;
    bool owned = true;

    ~BuiltStrings() {
        if (owned)
            for (const WebRtcGuestString& string : strings)
                ReleaseString(string);
    }
};

std::vector<WebRtcGuestString> ReadStrings(const WebRtcGuestStringVector& vector, const char* function) {
    const auto begin = reinterpret_cast<std::uintptr_t>(vector.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(vector.end);
    const auto capacityEnd = reinterpret_cast<std::uintptr_t>(vector.capacityEnd);
    if (end < begin || capacityEnd < end || (!begin && capacityEnd) || begin % alignof(WebRtcGuestString) ||
        (end - begin) % sizeof(WebRtcGuestString) || (capacityEnd - begin) % sizeof(WebRtcGuestString))
        throw std::invalid_argument(InvalidVector);
    std::vector<WebRtcGuestString> strings((end - begin) / sizeof(WebRtcGuestString));
    if (!strings.empty() && !GuestCopyIn_nid_no_patch(strings.data(), vector.begin, strings.size() * sizeof(WebRtcGuestString)))
        GuestFault_nid_no_patch(function);
    for (const WebRtcGuestString& string : strings)
        if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity ||
            (string.capacity > WebRtcGuestStringInlineCapacity && !string.pointer))
            throw std::invalid_argument(InvalidVector);
    return strings;
}

}

extern "C" {

std::size_t APS5_VABI _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(
    const char* source, std::size_t sourceSize, char delimiter, WebRtcGuestStringVector* fields) {
    if (sourceSize != 0 && (!source || !ProbeReadable(source, sourceSize)))
        GuestFault_nid_no_patch(__func__);
    std::string text(sourceSize, '\0');
    if (sourceSize != 0 && (!source || !GuestCopyIn_nid_no_patch(text.data(), source, sourceSize)))
        GuestFault_nid_no_patch(__func__);
    std::vector<std::string_view> tokens;
    std::size_t last = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == delimiter) {
            if (index != last)
                tokens.push_back(std::string_view(text).substr(last, index - last));
            last = index + 1;
        }
    }
    if (last != text.size())
        tokens.push_back(std::string_view(text).substr(last));

    WebRtcGuestStringVector vector{};
    if (!fields || !GuestCopyIn_nid_no_patch(&vector, fields, sizeof(vector)) || !Writable(fields, sizeof(vector)))
        GuestFault_nid_no_patch(__func__);
    const std::vector<WebRtcGuestString> existing = ReadStrings(vector, __func__);
    const std::size_t capacity = static_cast<std::size_t>(vector.capacityEnd - vector.begin);
    std::size_t grown = capacity;
    while (grown < tokens.size())
        grown = std::max(grown + 1, grown + grown / 2);
    if (grown == capacity && capacity != 0 && !Writable(vector.begin, capacity * sizeof(WebRtcGuestString)))
        GuestFault_nid_no_patch(__func__);

    BuiltStrings built;
    built.strings.reserve(tokens.size());
    for (std::string_view token : tokens)
        built.strings.push_back(MakeString(token));
    WebRtcGuestString* storage = vector.begin;
    if (grown != capacity)
        storage = static_cast<WebRtcGuestString*>(WebRtcModuleStorage::Allocate(grown * sizeof(WebRtcGuestString)));

    for (const WebRtcGuestString& string : existing)
        ReleaseString(string);
    if (!built.strings.empty())
        std::memcpy(storage, built.strings.data(), built.strings.size() * sizeof(WebRtcGuestString));
    built.owned = false;
    if (storage != vector.begin && vector.begin)
        WebRtcModuleStorage::Free(vector.begin, capacity * sizeof(WebRtcGuestString));
    vector.begin = storage;
    vector.end = storage + tokens.size();
    vector.capacityEnd = storage + grown;
    std::memcpy(fields, &vector, sizeof(vector));
    return tokens.size();
}

}
