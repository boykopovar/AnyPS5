/* Derived from api/video/video_frame_buffer.cc, api/media_types.cc, api/candidate.cc, rtc_base/checks.cc, rtc_base/ip_address.cc, rtc_base/socket_address.cc, rtc_base/network.cc, rtc_base/network_constants.cc, rtc_base/string_encode.cc, rtc_base/strings/string_builder.cc, system_wrappers/source/field_trial.cc and api/video_codecs/h264_profile_level_id.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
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
 *  Copyright 2016 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright 2006 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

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
 *  Copyright 2020 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright 2018 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright (c) 2014 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright (c) 2021 The WebRTC project authors. All Rights Reserved.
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
#include "prx/libwebrtc/include/NetworkManager.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

extern "C" {
[[noreturn]] void abort_nid_postfix(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
}

namespace {

constexpr std::size_t StringCapacityMask = 15;
constexpr std::size_t GuestChunk = 4096;
constexpr std::size_t Inet6AddressLength = 46;
constexpr std::size_t SimpleBuilderBytes = 1024;
constexpr char TrialSeparator = '/';
constexpr std::int32_t MediaTypeAudio = 0;
constexpr std::int32_t MediaTypeVideo = 1;
constexpr std::int32_t MediaTypeData = 2;
constexpr std::int32_t MediaTypeUnsupported = 3;
constexpr std::int32_t H264ProfileConstrainedBaseline = 0;
constexpr std::int32_t H264ProfileBaseline = 1;
constexpr std::int32_t H264ProfileMain = 2;
constexpr std::int32_t H264ProfileConstrainedHigh = 3;
constexpr std::int32_t H264ProfileHigh = 4;
constexpr std::int32_t H264ProfilePredictiveHigh444 = 5;
constexpr std::int32_t H264Level1b = 0;
constexpr std::int32_t AdapterTypeUnknown = 0;
constexpr std::int32_t AdapterTypeEthernet = 1 << 0;
constexpr std::int32_t AdapterTypeWifi = 1 << 1;
constexpr std::int32_t AdapterTypeCellular = 1 << 2;
constexpr std::int32_t AdapterTypeVpn = 1 << 3;
constexpr std::int32_t AdapterTypeLoopback = 1 << 4;
constexpr std::int32_t AdapterTypeAny = 1 << 5;
constexpr std::int32_t AdapterTypeCellular2g = 1 << 6;
constexpr std::int32_t AdapterTypeCellular3g = 1 << 7;
constexpr std::int32_t AdapterTypeCellular4g = 1 << 8;
constexpr std::int32_t AdapterTypeCellular5g = 1 << 9;

struct IpValue {
    std::int32_t family;
    WebRtcIn6Addr bytes;
};

const void* Field(const void* object, std::size_t offset, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(object);
    if (!object || address > std::numeric_limits<std::uintptr_t>::max() - offset)
        GuestFault_nid_no_patch(function);
    return reinterpret_cast<const void*>(address + offset);
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* function) {
    if (!source || !GuestCopyIn_nid_no_patch(destination, source, bytes))
        GuestFault_nid_no_patch(function);
}

std::string ReadText(const char* data, std::size_t size, const char* function) {
    if (size == 0)
        return {};
    if (!data || !GuestReadable_nid_no_patch(data, size))
        GuestFault_nid_no_patch(function);
    std::string text;
    std::array<char, GuestChunk> chunk{};
    for (std::size_t offset = 0; offset < size; offset += chunk.size()) {
        const std::size_t count = std::min(chunk.size(), size - offset);
        CopyIn(chunk.data(), data + offset, count, function);
        text.append(chunk.data(), count);
    }
    return text;
}

std::string ReadCString(const char* data, const char* function) {
    std::string text;
    std::array<char, GuestChunk> chunk{};
    auto address = reinterpret_cast<std::uintptr_t>(data);
    for (;;) {
        const std::size_t count = GuestChunk - address % GuestChunk;
        CopyIn(chunk.data(), reinterpret_cast<const void*>(address), count, function);
        if (const auto* end = static_cast<const char*>(std::memchr(chunk.data(), 0, count))) {
            text.append(chunk.data(), static_cast<std::size_t>(end - chunk.data()));
            return text;
        }
        text.append(chunk.data(), count);
        address += count;
    }
}

std::string ReadString(const WebRtcGuestString& string, const char* function) {
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity)
        throw std::invalid_argument(function);
    if (string.capacity <= WebRtcGuestStringInlineCapacity)
        return std::string(string.buffer, string.size);
    return ReadText(string.pointer, string.size, function);
}

std::size_t GrownCapacity(std::size_t capacity, std::size_t size) {
    if (size <= capacity)
        return capacity;
    const std::size_t rounded = size | StringCapacityMask;
    if (capacity / 2 > rounded / 3)
        return capacity + capacity / 2;
    return rounded;
}

class ResultText {
public:
    ResultText() = default;
    explicit ResultText(std::string_view text) { Append(text); }

    void Append(std::string_view text) {
        text_.append(text);
        capacity_ = GrownCapacity(capacity_, text_.size());
    }

    const std::string& Text() const { return text_; }
    std::size_t Capacity() const { return capacity_; }

private:
    std::string text_;
    std::size_t capacity_ = WebRtcGuestStringInlineCapacity;
};

WebRtcGuestString MakeString(const ResultText& result) {
    const std::string& text = result.Text();
    WebRtcGuestString value{};
    value.reserved = 0;
    if (result.Capacity() <= WebRtcGuestStringInlineCapacity) {
        std::memcpy(value.buffer, text.data(), text.size());
        value.buffer[text.size()] = '\0';
    } else {
        auto* data = static_cast<char*>(GuestStringStorage::Allocate(result.Capacity() + 1));
        std::memcpy(data, text.data(), text.size());
        data[text.size()] = '\0';
        value.pointer = data;
    }
    value.size = text.size();
    value.capacity = result.Capacity();
    return value;
}

void ReleaseString(WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
}

void RequireResult(void* result, std::size_t bytes, const char* function) {
    if (!result)
        GuestFault_nid_no_patch(function);
    const GuestArena::HostWrite write(result, bytes);
    if (!write.Open() || !GuestWritable_nid_no_patch(result, bytes))
        GuestFault_nid_no_patch(function);
}

WebRtcGuestString* StoreString(WebRtcGuestString* result, const ResultText& text, const char* function) {
    RequireResult(result, sizeof(*result), function);
    WebRtcGuestString value = MakeString(text);
    if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) {
        ReleaseString(value);
        GuestFault_nid_no_patch(function);
    }
    return result;
}

WebRtcOptionalGuestString* StoreOptional(WebRtcOptionalGuestString* result, std::optional<std::string_view> text, const char* function) {
    RequireResult(result, offsetof(WebRtcOptionalGuestString, engaged) + sizeof(bool), function);
    const bool engaged = text.has_value();
    if (!engaged) {
        const unsigned char nullState = 0;
        if (!GuestCopyOut_nid_no_patch(result, &nullState, sizeof(nullState)) ||
            !GuestCopyOut_nid_no_patch(&result->engaged, &engaged, sizeof(engaged)))
            GuestFault_nid_no_patch(function);
        return result;
    }
    WebRtcGuestString value = MakeString(ResultText(*text));
    if (!GuestCopyOut_nid_no_patch(&result->value, &value, sizeof(value)) ||
        !GuestCopyOut_nid_no_patch(&result->engaged, &engaged, sizeof(engaged))) {
        ReleaseString(value);
        GuestFault_nid_no_patch(function);
    }
    return result;
}

IpValue ReadIp(const WebRtcIpAddress* address, const char* function) {
    IpValue ip{};
    CopyIn(&ip.family, Field(address, offsetof(WebRtcIpAddress, family), function), sizeof(ip.family), function);
    if (ip.family == WebRtcAfInet)
        CopyIn(&ip.bytes, Field(address, offsetof(WebRtcIpAddress, address), function), sizeof(WebRtcInAddr), function);
    else if (ip.family == WebRtcAfInet6)
        CopyIn(&ip.bytes, Field(address, offsetof(WebRtcIpAddress, address), function), sizeof(WebRtcIn6Addr), function);
    return ip;
}

std::string IpToString(const IpValue& ip) {
    if (ip.family != WebRtcAfInet && ip.family != WebRtcAfInet6)
        return {};
    char text[Inet6AddressLength] = {};
    if (!inet_ntop_nid_postfix(ip.family, &ip.bytes, text, sizeof(text)))
        return {};
    return std::string(text);
}

std::string IpToSensitiveString(const IpValue& ip) {
    if (ip.family == WebRtcAfInet) {
        std::string address = IpToString(ip);
        const std::size_t position = address.rfind('.');
        if (position == std::string::npos)
            return {};
        address.resize(position);
        address += ".x";
        return address;
    }
    if (ip.family == WebRtcAfInet6) {
        const std::uint8_t* bytes = ip.bytes.bytes;
        char text[Inet6AddressLength] = {};
        const int length = std::snprintf(text, sizeof(text), "%x:%x:%x:x:x:x:x:x",
            (bytes[0] << 8) + bytes[1], (bytes[2] << 8) + bytes[3], (bytes[4] << 8) + bytes[5]);
        return std::string(text, static_cast<std::size_t>(length));
    }
    return {};
}

std::string_view AdapterTypeText(std::int32_t type) {
    switch (type) {
    case AdapterTypeAny:
        return "Wildcard";
    case AdapterTypeUnknown:
        return "Unknown";
    case AdapterTypeEthernet:
        return "Ethernet";
    case AdapterTypeWifi:
        return "Wifi";
    case AdapterTypeCellular:
        return "Cellular";
    case AdapterTypeCellular2g:
        return "Cellular2G";
    case AdapterTypeCellular3g:
        return "Cellular3G";
    case AdapterTypeCellular4g:
        return "Cellular4G";
    case AdapterTypeCellular5g:
        return "Cellular5G";
    case AdapterTypeVpn:
        return "VPN";
    case AdapterTypeLoopback:
        return "Loopback";
    default:
        return {};
    }
}

std::string Decimal(std::int32_t value) {
    char text[32];
    const int length = std::snprintf(text, sizeof(text), "%d", value);
    return std::string(text, static_cast<std::size_t>(length));
}

std::string SocketAddressText(const WebRtcSocketAddress* address, bool sensitive, const char* function) {
    WebRtcSocketAddress host{};
    CopyIn(&host, address, sizeof(host), function);
    std::string text;
    if (!host.literal && host.hostname.size != 0) {
        text = ReadString(host.hostname, function);
    } else {
        IpValue ip{host.ip.family, {}};
        std::memcpy(&ip.bytes, &host.ip.address, sizeof(ip.bytes));
        const std::string ipText = sensitive ? IpToSensitiveString(ip) : IpToString(ip);
        text = ip.family == WebRtcAfInet6 ? "[" + ipText + "]" : ipText;
    }
    std::array<char, SimpleBuilderBytes> buffer{};
    std::size_t size = 0;
    for (const std::string_view piece : {std::string_view(text), std::string_view(":")}) {
        const std::size_t added = std::min(piece.size(), buffer.size() - size - 1);
        std::memcpy(buffer.data() + size, piece.data(), added);
        size += added;
        buffer[size] = '\0';
    }
    const int length = std::snprintf(buffer.data() + size, buffer.size() - size, "%d", static_cast<int>(host.port));
    if (length >= 0)
        size += std::min(static_cast<std::size_t>(length), buffer.size() - 1 - size);
    return std::string(buffer.data());
}

[[noreturn]] void UnreachableCodeReached() {
    char message[128];
    const int length = snprintf_nid_postfix(message, sizeof(message),
        "\n\n#\n# Unreachable code reached (file and line unknown)\n# last system error: %u\n# ", static_cast<unsigned>(*__error_nid_postfix()));
    fflush_nid_postfix(&_Stdout_nid_postfix);
    fwrite_nid_postfix(message, static_cast<std::size_t>(length), 1, &_Stderr_nid_postfix);
    fflush_nid_postfix(&_Stderr_nid_postfix);
    abort_nid_postfix(0, 0, 0, 0, 0, 0);
}

}

extern "C" {

WebRtcGuestString* APS5_VABI _ZNK6webrtc16VideoFrameBuffer22storage_representationB8__sce_v2Ev_nid_postfix(WebRtcGuestString* result, const void*) {
    return StoreString(result, ResultText("?"), __func__);
}

WebRtcGuestString* APS5_VABI _ZN7cricket17MediaTypeToStringB8__sce_v2ENS_9MediaTypeE_nid_postfix(WebRtcGuestString* result, std::int32_t type) {
    switch (type) {
    case MediaTypeAudio:
        return StoreString(result, ResultText("audio"), __func__);
    case MediaTypeVideo:
        return StoreString(result, ResultText("video"), __func__);
    case MediaTypeData:
        return StoreString(result, ResultText("data"), __func__);
    case MediaTypeUnsupported:
        return StoreString(result, ResultText(""), __func__);
    default:
        UnreachableCodeReached();
    }
}

WebRtcGuestString* APS5_VABI _ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(WebRtcGuestString* result, const WebRtcIpAddress* address) {
    const IpValue ip = ReadIp(address, __func__);
    return StoreString(result, ResultText(IpToString(ip)), __func__);
}

WebRtcGuestString* APS5_VABI _ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(WebRtcGuestString* result, const WebRtcSocketAddress* address) {
    return StoreString(result, ResultText(SocketAddressText(address, true, __func__)), __func__);
}

WebRtcGuestString* APS5_VABI _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(WebRtcGuestString* result, const WebRtcCandidate* candidate, bool sensitive) {
    const char* const function = __func__;
    const auto field = [&](std::size_t offset) { return Field(candidate, offset, function); };
    const auto text = [&](std::size_t offset) {
        WebRtcGuestString string{};
        CopyIn(&string, field(offset), sizeof(string), function);
        return ReadString(string, function);
    };
    const auto value = [&]<typename T>(std::size_t offset, T) {
        T read{};
        CopyIn(&read, field(offset), sizeof(read), function);
        return read;
    };
    const std::string address = SocketAddressText(
        static_cast<const WebRtcSocketAddress*>(field(offsetof(WebRtcCandidate, address))), sensitive, function);
    const std::string relatedAddress = SocketAddressText(
        static_cast<const WebRtcSocketAddress*>(field(offsetof(WebRtcCandidate, relatedAddress))), sensitive, function);
    ResultText output;
    output.Append("Cand[");
    output.Append(text(offsetof(WebRtcCandidate, transportName)));
    output.Append(":");
    output.Append(text(offsetof(WebRtcCandidate, foundation)));
    output.Append(":");
    output.Append(Decimal(value(offsetof(WebRtcCandidate, component), std::int32_t{})));
    output.Append(":");
    output.Append(text(offsetof(WebRtcCandidate, protocol)));
    output.Append(":");
    output.Append(std::to_string(value(offsetof(WebRtcCandidate, priority), std::uint32_t{})));
    output.Append(":");
    output.Append(address);
    output.Append(":");
    const WebRtcStringView typeName = _ZN6webrtc24IceCandidateTypeToStringB8__sce_v2ENS_16IceCandidateTypeE_nid_postfix(
        value(offsetof(WebRtcCandidate, type), std::int32_t{}));
    output.Append(std::string_view(typeName.data, typeName.size));
    output.Append(":");
    output.Append(relatedAddress);
    output.Append(":");
    output.Append(text(offsetof(WebRtcCandidate, username)));
    output.Append(":");
    output.Append(text(offsetof(WebRtcCandidate, password)));
    output.Append(":");
    output.Append(Decimal(value(offsetof(WebRtcCandidate, networkId), std::uint16_t{})));
    output.Append(":");
    output.Append(Decimal(value(offsetof(WebRtcCandidate, networkCost), std::uint16_t{})));
    output.Append(":");
    output.Append(std::to_string(value(offsetof(WebRtcCandidate, generation), std::uint32_t{})));
    output.Append("]");
    return StoreString(result, output, function);
}

WebRtcGuestString* APS5_VABI _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(
    WebRtcGuestString* result, const char* name, std::size_t nameSize, const WebRtcIpAddress* prefix, std::int32_t prefixLength) {
    ResultText key;
    key.Append(ReadText(name, nameSize, __func__));
    key.Append("%");
    key.Append(IpToString(ReadIp(prefix, __func__)));
    key.Append("/");
    key.Append(Decimal(prefixLength));
    return StoreString(result, key, __func__);
}

WebRtcGuestString* APS5_VABI _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(WebRtcGuestString* result, const WebRtcNetwork* network) {
    WebRtcGuestString descriptionString{};
    CopyIn(&descriptionString, Field(network, offsetof(WebRtcNetwork, description), __func__), sizeof(descriptionString), __func__);
    const std::string description = ReadString(descriptionString, __func__);
    const IpValue prefix = ReadIp(static_cast<const WebRtcIpAddress*>(Field(network, offsetof(WebRtcNetwork, prefix), __func__)), __func__);
    std::int32_t prefixLength = 0;
    CopyIn(&prefixLength, Field(network, offsetof(WebRtcNetwork, prefixLength), __func__), sizeof(prefixLength), __func__);
    std::int32_t type = 0;
    CopyIn(&type, Field(network, offsetof(WebRtcNetwork, type), __func__), sizeof(type), __func__);
    std::int32_t underlyingType = 0;
    CopyIn(&underlyingType, Field(network, offsetof(WebRtcNetwork, underlyingTypeForVpn), __func__), sizeof(underlyingType), __func__);
    std::uint16_t id = 0;
    CopyIn(&id, Field(network, offsetof(WebRtcNetwork, id), __func__), sizeof(id), __func__);
    ResultText text;
    text.Append("Net[");
    text.Append(std::string_view(description).substr(0, description.find(' ')));
    text.Append(":");
    text.Append(IpToSensitiveString(prefix));
    text.Append("/");
    text.Append(Decimal(prefixLength));
    text.Append(":");
    text.Append(AdapterTypeText(type));
    if (type == AdapterTypeVpn) {
        text.Append("/");
        text.Append(AdapterTypeText(underlyingType));
    }
    text.Append(":id=");
    text.Append(Decimal(id));
    text.Append("]");
    return StoreString(result, text, __func__);
}

WebRtcGuestString* APS5_VABI _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(
    WebRtcGuestString* result, const char* name, std::size_t nameSize) {
    const char* trials = webrtc::field_trial::GetFieldTrialString();
    if (!trials)
        return StoreString(result, ResultText(), __func__);
    const std::string text = ReadCString(trials, __func__);
    const std::string_view trialsString(text);
    std::optional<std::string> wanted;
    std::size_t next = 0;
    while (next < trialsString.size()) {
        const std::size_t nameEnd = trialsString.find(TrialSeparator, next);
        if (nameEnd == std::string_view::npos || nameEnd == next)
            break;
        const std::size_t valueEnd = trialsString.find(TrialSeparator, nameEnd + 1);
        if (valueEnd == std::string_view::npos || valueEnd == nameEnd + 1)
            break;
        const std::string_view fieldName = trialsString.substr(next, nameEnd - next);
        const std::string_view fieldValue = trialsString.substr(nameEnd + 1, valueEnd - nameEnd - 1);
        next = valueEnd + 1;
        if (fieldName.size() != nameSize)
            continue;
        if (!wanted)
            wanted = ReadText(name, nameSize, __func__);
        if (*wanted == fieldName)
            return StoreString(result, ResultText(fieldValue), __func__);
    }
    return StoreString(result, ResultText(), __func__);
}

WebRtcOptionalGuestString* APS5_VABI _ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(
    WebRtcOptionalGuestString* result, const WebRtcH264ProfileLevelId* profileLevelId) {
    WebRtcH264ProfileLevelId id{};
    CopyIn(&id, profileLevelId, sizeof(id), __func__);
    if (id.level == H264Level1b) {
        switch (id.profile) {
        case H264ProfileConstrainedBaseline:
            return StoreOptional(result, "42f00b", __func__);
        case H264ProfileBaseline:
            return StoreOptional(result, "42100b", __func__);
        case H264ProfileMain:
            return StoreOptional(result, "4d100b", __func__);
        default:
            return StoreOptional(result, std::nullopt, __func__);
        }
    }
    const char* profileIdcIop = nullptr;
    switch (id.profile) {
    case H264ProfileConstrainedBaseline:
        profileIdcIop = "42e0";
        break;
    case H264ProfileBaseline:
        profileIdcIop = "4200";
        break;
    case H264ProfileMain:
        profileIdcIop = "4d00";
        break;
    case H264ProfileConstrainedHigh:
        profileIdcIop = "640c";
        break;
    case H264ProfileHigh:
        profileIdcIop = "6400";
        break;
    case H264ProfilePredictiveHigh444:
        profileIdcIop = "f400";
        break;
    default:
        return StoreOptional(result, std::nullopt, __func__);
    }
    char text[7];
    std::snprintf(text, sizeof(text), "%s%02x", profileIdcIop, static_cast<unsigned>(id.level));
    return StoreOptional(result, std::string_view(text), __func__);
}

}
