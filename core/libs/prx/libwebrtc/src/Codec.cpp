// https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/media/base/codec.cc
// https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/modules/audio_coding/codecs/opus/audio_coder_opus_common.cc
/*
 *  Copyright (c) 2004 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright (c) 2019 The WebRTC project authors. All Rights Reserved.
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
#include "prx/libwebrtc/src/SdpFormatStorage.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/libc.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace WebRtcSdpStorage;

namespace {

constexpr std::size_t LargeVectorBytes = 0x1000;

void APS5_VABI DeleteRtpCodecParameters_nid_no_patch(WebRtcRtpCodecParameters* parameters) {
    DestroyRtpCodecParameters_nid_no_patch(parameters);
    _ZdlPv_nid_postfix(parameters);
}

void* CodecParametersVtable[] = {
    nullptr, nullptr,
    reinterpret_cast<void*>(&DestroyRtpCodecParameters_nid_no_patch),
    reinterpret_cast<void*>(&DeleteRtpCodecParameters_nid_no_patch),
};

WebRtcRtpCodecParameters* APS5_VABI CodecToCodecParameters_nid_no_patch(WebRtcRtpCodecParameters* result, const WebRtcCodec* codec) {
    constexpr const char* message = "Codec::ToCodecParameters requires a valid codec and output";
    RequireWritable(result, sizeof(*result), message);
    WebRtcCodec snapshot{};
    CopyInChecked(&snapshot, codec, sizeof(snapshot), message);
    if (snapshot.type != 0 && snapshot.type != WebRtcCodecTypeVideo)
        throw std::invalid_argument("Codec::ToCodecParameters invalid codec type");
    ValidateString(snapshot.name, message);
    StringGuard name;
    CopyString(snapshot.name, name.value, message);
    name.active = true;
    WebRtcRtpCodecParameters output{};
    output.codec.vtable = CodecParametersVtable + 2;
    output.codec.name = name.value;
    output.codec.kind = snapshot.type;
    output.codec.clockRate = snapshot.clockrate;
    output.codec.hasClockRate = true;
    if (snapshot.type == 0) {
        output.codec.numChannels = static_cast<std::int32_t>(snapshot.channels);
        output.codec.hasNumChannels = true;
    }
    output.payloadType = snapshot.id;
    NodeGuard map{CloneMap(snapshot.params, EndNode(codec->params), output.codec.parameters, message)};
    if (output.codec.parameters.root)
        output.codec.parameters.root->links.parent = EndNode(result->codec.parameters);
    else
        output.codec.parameters.beginNode = EndNode(result->codec.parameters);
    if (!GuestCopyOut_nid_no_patch(result, &output, sizeof(output)))
        throw std::invalid_argument(message);
    name.active = false;
    map.active = false;
    return result;
}

void APS5_VABI DeleteCodec_nid_no_patch(WebRtcCodec* codec) {
    _ZN7cricket5CodecD1Ev_nid_postfix(codec);
    _ZdlPv_nid_postfix(codec);
}

void* const CodecVtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&_ZN7cricket5CodecD1Ev_nid_postfix),
    reinterpret_cast<void*>(&DeleteCodec_nid_no_patch),
    reinterpret_cast<void*>(&CodecToCodecParameters_nid_no_patch),
};

void InitOptionalEmpty(WebRtcOptionalString& optional, const char* message) {
    const unsigned char zero = 0;
    const bool disengaged = false;
    CopyOutChecked(&optional.value, &zero, sizeof(zero), message);
    CopyOutChecked(&optional.engaged, &disengaged, sizeof(disengaged), message);
}

void ValidateOptional(const WebRtcOptionalString& optional, const char* message) {
    if (optional.engaged)
        ValidateString(optional.value, message);
}

void ReleaseOptional(WebRtcOptionalString& optional) {
    if (optional.engaged)
        ReleaseString(optional.value);
}

std::size_t ValidateFeedback(const WebRtcFeedbackParamVector& params, const char* message) {
    if (!params.begin) {
        if (params.end || params.capacityEnd)
            throw std::invalid_argument(message);
        return 0;
    }
    const auto begin = reinterpret_cast<std::uintptr_t>(params.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(params.end);
    const auto capacityEnd = reinterpret_cast<std::uintptr_t>(params.capacityEnd);
    if (end < begin || capacityEnd < end || capacityEnd == begin)
        throw std::invalid_argument(message);
    if ((end - begin) % sizeof(WebRtcFeedbackParam) != 0 || (capacityEnd - begin) % sizeof(WebRtcFeedbackParam) != 0)
        throw std::invalid_argument(message);
    if (capacityEnd - begin >= LargeVectorBytes) {
        void* raw = nullptr;
        CopyInChecked(&raw, static_cast<const void* const*>(static_cast<const void*>(params.begin)) - 1, sizeof(raw), message);
        if (!raw)
            throw std::invalid_argument(message);
    }
    const std::size_t count = (end - begin) / sizeof(WebRtcFeedbackParam);
    for (std::size_t index = 0; index < count; ++index) {
        WebRtcFeedbackParam entry{};
        CopyInChecked(&entry, params.begin + index, sizeof(entry), message);
        ValidateString(entry.id, message);
        ValidateString(entry.param, message);
    }
    return count;
}

std::string ReadGuestStringView(const char* data, std::size_t size, const char* message) {
    if (size == 0)
        return {};
    if (!data)
        throw std::invalid_argument(message);
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    if (size - 1 > std::numeric_limits<std::uintptr_t>::max() - address)
        throw std::invalid_argument(message);
    std::string result;
    std::array<char, 4096> scratch{};
    const char* cursor = data;
    std::size_t remaining = size;
    while (remaining > 0) {
        const std::size_t chunk = std::min(remaining, scratch.size());
        CopyInChecked(scratch.data(), cursor, chunk, message);
        result.append(scratch.data(), chunk);
        cursor += chunk;
        remaining -= chunk;
    }
    return result;
}

std::string ReadText(const WebRtcGuestString& string, const char* message) {
    ValidateString(string, message);
    std::string text(string.size, '\0');
    if (!text.empty())
        CopyInChecked(text.data(), WebRtcGuestStringData(string), text.size(), message);
    return text;
}

const WebRtcStringMapNode* FindParam(const WebRtcStringMap& params, const WebRtcStringMapNode* end, std::string_view key, const char* message) {
    VisitMapNodes(params, end, message, [](WebRtcStringMapNode*, const WebRtcStringMapNode&, std::size_t, bool) {});
    const WebRtcStringMapNode* candidate = nullptr;
    std::string candidateKey;
    for (const WebRtcStringMapNode* node = params.root; node;) {
        WebRtcStringMapNode copy{};
        CopyInChecked(&copy, node, sizeof(copy), message);
        std::string nodeKey = ReadText(copy.key, message);
        if (nodeKey.compare(key) >= 0) {
            candidate = node;
            candidateKey = std::move(nodeKey);
            node = copy.links.left;
        } else {
            node = copy.links.right;
        }
    }
    if (!candidate || key.compare(candidateKey) < 0)
        return nullptr;
    return candidate;
}

void AssignString(WebRtcGuestString* out, const std::string& text, const char* message) {
    WebRtcGuestString target{};
    CopyInChecked(&target, out, sizeof(target), message);
    ValidateString(target, message);
    RequireWritable(out, sizeof(*out), message);
    const std::size_t size = text.size();
    const char terminator = '\0';
    if (size <= target.capacity) {
        if (target.capacity > WebRtcGuestStringInlineCapacity) {
            RequireWritable(target.pointer, size + 1, message);
            if (size > 0)
                CopyOutChecked(target.pointer, text.data(), size, message);
            CopyOutChecked(target.pointer + size, &terminator, 1, message);
        } else {
            if (size > 0)
                std::memcpy(target.buffer, text.data(), size);
            target.buffer[size] = '\0';
        }
    } else {
        const std::size_t rounded = size | WebRtcGuestStringInlineCapacity;
        std::size_t capacity = rounded;
        if (target.capacity > WebRtcGuestStringInlineCapacity && target.capacity / 2 > rounded / 3)
            capacity = target.capacity + target.capacity / 2;
        auto* data = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
        std::memcpy(data, text.data(), size);
        data[size] = '\0';
        if (target.capacity > WebRtcGuestStringInlineCapacity)
            GuestStringStorage::Deallocate(target.pointer, target.capacity + 1);
        target.pointer = data;
        target.capacity = capacity;
    }
    target.size = size;
    CopyOutChecked(out, &target, sizeof(target), message);
}

}

extern "C" {

WebRtcCodec* APS5_VABI _ZN7cricket16CreateVideoCodecERKN6webrtc14SdpVideoFormatE_nid_postfix(WebRtcCodec* result, const WebRtcSdpVideoFormat* format) {
    constexpr const char* message = "CreateVideoCodec requires a valid format and a writable result";
    RequireWritable(result, sizeof(*result), message);
    WebRtcSdpVideoFormat snapshot{};
    CopyInChecked(&snapshot, format, sizeof(snapshot), message);
    ValidateString(snapshot.name, message);
    ValidateModes(snapshot.scalabilityModes, message);

    StringGuard nameGuard;
    CopyString(snapshot.name, nameGuard.value, message);
    nameGuard.active = true;

    WebRtcStringMap clonedMap{};
    CloneMap(snapshot.parameters, EndNode(format->parameters), clonedMap, message);

    const std::uint64_t modeCount = ModeCount(snapshot.scalabilityModes);
    const std::uint8_t* const sourceModes = ModesAllocated(snapshot.scalabilityModes) ? snapshot.scalabilityModes.allocated.data : snapshot.scalabilityModes.inlined;
    std::uint8_t* allocatedModes = nullptr;
    std::uint64_t allocatedCapacity = 0;
    if (modeCount > WebRtcScalabilityModeCount) {
        allocatedCapacity = std::max<std::uint64_t>(2 * WebRtcScalabilityModeCount, modeCount);
        try {
            allocatedModes = static_cast<std::uint8_t*>(GuestStringStorage::Allocate(allocatedCapacity));
        } catch (...) {
            std::vector<WebRtcStringMapNode*> nodes;
            ValidateMapNodes(clonedMap, message, nodes);
            DestroyMapNodes(nodes, clonedMap);
            throw;
        }
        try {
            CopyInChecked(allocatedModes, sourceModes, modeCount, message);
        } catch (...) {
            GuestStringStorage::Deallocate(allocatedModes, allocatedCapacity);
            std::vector<WebRtcStringMapNode*> nodes;
            ValidateMapNodes(clonedMap, message, nodes);
            DestroyMapNodes(nodes, clonedMap);
            throw;
        }
    }

    const void* const vtable = CodecVtable + 2;
    const std::uint32_t type = WebRtcCodecTypeVideo;
    const std::int32_t id = WebRtcCodecIdNotSet;
    const std::int32_t clockrate = WebRtcVideoCodecClockrate;
    const std::uint32_t zero32 = 0;
    const std::size_t zeroSize = 0;
    CopyOutChecked(&result->vtable, &vtable, sizeof(result->vtable), message);
    CopyOutChecked(&result->type, &type, sizeof(result->type), message);
    CopyOutChecked(&result->id, &id, sizeof(result->id), message);
    CopyOutChecked(&result->name, &nameGuard.value, sizeof(result->name), message);
    nameGuard.active = false;
    CopyOutChecked(&result->clockrate, &clockrate, sizeof(result->clockrate), message);
    CopyOutChecked(&result->bitrate, &zero32, sizeof(result->bitrate), message);
    CopyOutChecked(&result->channels, &zeroSize, sizeof(result->channels), message);
    InitOptionalEmpty(result->packetization, message);
    if (allocatedModes) {
        WebRtcScalabilityModeVector modes{};
        modes.allocated.data = allocatedModes;
        modes.allocated.capacity = allocatedCapacity;
        modes.sizeAndIsAllocated = (modeCount << 1) | 1;
        CopyOutChecked(&result->scalabilityModes, &modes, sizeof(modes), message);
    } else {
        if (modeCount > 0)
            CopyOutChecked(result->scalabilityModes.inlined, sourceModes, modeCount, message);
        const std::uint64_t sizeAndIsAllocated = modeCount << 1;
        CopyOutChecked(&result->scalabilityModes.sizeAndIsAllocated, &sizeAndIsAllocated, sizeof(sizeAndIsAllocated), message);
    }
    InitOptionalEmpty(result->txMode, message);
    WebRtcStringMap outputParams = clonedMap;
    if (outputParams.size == 0) {
        outputParams.beginNode = EndNode(result->params);
    } else {
        WebRtcStringMapNode* parent = EndNode(result->params);
        CopyOutChecked(&outputParams.root->links.parent, &parent, sizeof(parent), message);
    }
    CopyOutChecked(&result->params, &outputParams, sizeof(outputParams), message);
    const WebRtcFeedbackParamVector emptyFeedback{nullptr, nullptr, nullptr};
    CopyOutChecked(&result->feedbackParams, &emptyFeedback, sizeof(emptyFeedback), message);
    return result;
}

void APS5_VABI _ZN7cricket5CodecD1Ev_nid_postfix(WebRtcCodec* codec) {
    constexpr const char* message = "Codec destructor requires a valid object";
    RequireWritable(codec, sizeof(*codec), message);
    WebRtcCodec snapshot{};
    CopyInChecked(&snapshot, codec, sizeof(snapshot), message);
    std::vector<WebRtcStringMapNode*> nodes;
    ValidateString(snapshot.name, message);
    ValidateOptional(snapshot.packetization, message);
    ValidateModes(snapshot.scalabilityModes, message);
    ValidateOptional(snapshot.txMode, message);
    VisitMapNodes(snapshot.params, EndNode(codec->params), message,
                  [&](WebRtcStringMapNode* address, const WebRtcStringMapNode&, std::size_t, bool) {
                      nodes.push_back(address);
                  });
    const std::size_t feedbackCount = ValidateFeedback(snapshot.feedbackParams, message);

    for (std::size_t index = feedbackCount; index > 0; --index) {
        WebRtcFeedbackParam entry{};
        CopyInChecked(&entry, snapshot.feedbackParams.begin + (index - 1), sizeof(entry), message);
        ReleaseString(entry.param);
        ReleaseString(entry.id);
        CopyOutChecked(snapshot.feedbackParams.begin + (index - 1), &entry, sizeof(entry), message);
    }
    if (snapshot.feedbackParams.begin) {
        const auto capacityBytes = static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(snapshot.feedbackParams.capacityEnd) - reinterpret_cast<std::uintptr_t>(snapshot.feedbackParams.begin));
        WebRtcModuleStorage::Free(snapshot.feedbackParams.begin, capacityBytes);
        const WebRtcFeedbackParamVector emptyFeedback{nullptr, nullptr, nullptr};
        CopyOutChecked(&codec->feedbackParams, &emptyFeedback, sizeof(emptyFeedback), message);
    }
    DestroyMapNodes(nodes, snapshot.params);
    snapshot.params.beginNode = EndNode(codec->params);
    CopyOutChecked(&codec->params, &snapshot.params, sizeof(snapshot.params), message);
    ReleaseOptional(snapshot.txMode);
    CopyOutChecked(&codec->txMode, &snapshot.txMode, sizeof(snapshot.txMode), message);
    if (ModesAllocated(snapshot.scalabilityModes)) {
        GuestStringStorage::Deallocate(snapshot.scalabilityModes.allocated.data, snapshot.scalabilityModes.allocated.capacity);
        const std::uint64_t zero = 0;
        CopyOutChecked(&codec->scalabilityModes.sizeAndIsAllocated, &zero, sizeof(zero), message);
    }
    ReleaseOptional(snapshot.packetization);
    CopyOutChecked(&codec->packetization, &snapshot.packetization, sizeof(snapshot.packetization), message);
    ReleaseString(snapshot.name);
    CopyOutChecked(&codec->name, &snapshot.name, sizeof(snapshot.name), message);
}

bool APS5_VABI _ZNK7cricket5Codec8GetParamERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPS7__nid_postfix(const WebRtcCodec* codec, const WebRtcGuestString* name, WebRtcGuestString* out) {
    constexpr const char* message = "Codec::GetParam requires a valid codec, name and output string";
    WebRtcCodec snapshot{};
    CopyInChecked(&snapshot, codec, sizeof(snapshot), message);
    WebRtcGuestString key{};
    CopyInChecked(&key, name, sizeof(key), message);
    const std::string text = ReadText(key, message);
    const WebRtcStringMapNode* const node = FindParam(snapshot.params, EndNode(codec->params), text, message);
    if (!node)
        return false;
    if (out == &node->value)
        return true;
    WebRtcGuestString value{};
    CopyInChecked(&value, &node->value, sizeof(value), message);
    AssignString(out, ReadText(value, message), message);
    return true;
}

WebRtcOptionalString* APS5_VABI _ZN6webrtc18GetFormatParameterERKNS_14SdpAudioFormatENSt8__sce_v217basic_string_viewIcNS3_11char_traitsIcEEEE_nid_postfix(
    WebRtcOptionalString* result,
    const WebRtcSdpAudioFormat* format,
    const char* nameData,
    std::size_t nameSize) {
    constexpr const char* message = "GetFormatParameter requires valid arguments";
    RequireWritable(result, sizeof(*result), message);
    WebRtcSdpAudioFormat formatSnapshot{};
    CopyInChecked(&formatSnapshot, format, sizeof(formatSnapshot), message);
    const std::string key = ReadGuestStringView(nameData, nameSize, message);

    const auto* formatParameters = reinterpret_cast<const WebRtcStringMap*>(
        reinterpret_cast<std::uintptr_t>(format) + offsetof(WebRtcSdpAudioFormat, parameters));
    const auto* endNode = reinterpret_cast<const WebRtcStringMapNode*>(
        reinterpret_cast<std::uintptr_t>(formatParameters) + offsetof(WebRtcStringMap, root));
    WebRtcGuestString matchedValue{};
    bool found = false;
    VisitMapNodes(formatSnapshot.parameters, endNode, message, [&](const WebRtcStringMapNode*, const WebRtcStringMapNode& node, std::size_t, bool) {
        if (!found && ReadText(node.key, message) == key) {
            matchedValue = node.value;
            found = true;
        }
    });

    WebRtcOptionalString output{};
    if (!found) {
        CopyOutChecked(result, &output, sizeof(output), message);
        return result;
    }

    StringGuard valueGuard;
    CopyString(matchedValue, valueGuard.value, message);
    valueGuard.active = true;
    output.value = valueGuard.value;
    output.engaged = 1;
    CopyOutChecked(result, &output, sizeof(output), message);
    valueGuard.active = false;
    return result;
}

}
