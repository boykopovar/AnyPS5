/* Derived from modules/rtp_rtcp/source/rtp_packet.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/* Derived from rtc_base/copy_on_write_buffer.h@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/* Derived from rtc_base/buffer.h@8d78f5de6c27b2c793039989ea381f1428fb0100 */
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
 *  Copyright 2016 The WebRTC Project Authors. All rights reserved.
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
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

constexpr std::size_t FixedHeaderSize = 12;
constexpr std::uint8_t RtpVersion = 2;
constexpr std::uint16_t OneByteExtensionProfileId = 0xBEDE;
constexpr std::uint16_t TwoByteExtensionProfileId = 0x1000;
constexpr std::uint16_t TwoByteExtensionProfileIdAppBitsFilter = 0xfff0;
constexpr std::size_t OneByteExtensionHeaderLength = 1;
constexpr std::size_t TwoByteExtensionHeaderLength = 2;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

struct RefCountedBufferSnapshot {
    std::size_t size;
    std::size_t capacity;
    std::uint8_t* data;
    int refCount;
};

static_assert(sizeof(RefCountedBufferSnapshot) == sizeof(WebRtcRefCountedBuffer));

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template<typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool ReadBacking(const WebRtcRefCountedBuffer* backing, RefCountedBufferSnapshot& out) {
    if (!backing) return false;
    if (reinterpret_cast<std::uintptr_t>(backing) % alignof(WebRtcRefCountedBuffer) != 0) return false;
    if (!CopyIn(backing, out)) return false;
    out.refCount = backing->refCount.load(std::memory_order_acquire);
    return true;
}

bool ValidateBuffer(const WebRtcCopyOnWriteBuffer& buffer, RefCountedBufferSnapshot& backing) {
    backing = {};
    if (!buffer.buffer)
        return buffer.offset == 0 && buffer.size == 0;
    if (!ReadBacking(buffer.buffer, backing))
        return false;
    if (buffer.offset > backing.capacity || buffer.size > backing.capacity - buffer.offset)
        return false;
    if (backing.size > backing.capacity)
        return false;
    if (backing.capacity != 0 && !backing.data)
        return false;
    return true;
}

bool ValidateExtensionEntries(const WebRtcRtpExtensionInfoVector& entries, std::size_t& capacity) {
    if (!entries.begin && !entries.end && !entries.capacityEnd) {
        capacity = 0;
        return true;
    }
    if (!entries.begin || !entries.end || !entries.capacityEnd)
        return false;
    const auto beginAddr = reinterpret_cast<std::uintptr_t>(entries.begin);
    const auto endAddr = reinterpret_cast<std::uintptr_t>(entries.end);
    const auto capAddr = reinterpret_cast<std::uintptr_t>(entries.capacityEnd);
    if (endAddr < beginAddr || capAddr < endAddr)
        return false;
    const std::size_t usedBytes = endAddr - beginAddr;
    const std::size_t capBytes = capAddr - beginAddr;
    if (usedBytes % sizeof(WebRtcRtpExtensionInfo) != 0 || capBytes % sizeof(WebRtcRtpExtensionInfo) != 0)
        return false;
    if (!Writable(entries.begin, capBytes))
        return false;
    capacity = capBytes / sizeof(WebRtcRtpExtensionInfo);
    return true;
}

std::uint32_t ReadBigEndian(const std::uint8_t* bytes, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < size; ++index)
        value = (value << 8) | bytes[index];
    return value;
}

WebRtcRtpExtensionInfo& FindOrCreateExtensionInfo(std::vector<WebRtcRtpExtensionInfo>& entries, int id) {
    for (auto& entry : entries) {
        if (entry.id == id)
            return entry;
    }
    entries.push_back({static_cast<std::uint8_t>(id), 0, 0});
    return entries.back();
}

void Clear(WebRtcRtpPacket* packet, const WebRtcRtpPacket& state, const RefCountedBufferSnapshot& backing) {
    if (!state.buffer.buffer)
        throw std::invalid_argument("RtpPacket::Parse cannot clear a packet without a buffer");
    const std::size_t capacity = backing.capacity - state.buffer.offset;
    if (capacity < FixedHeaderSize)
        throw std::invalid_argument("RtpPacket::Parse cannot clear a buffer smaller than the fixed header");
    if (!Writable(state.buffer.buffer, sizeof(WebRtcRefCountedBuffer)))
        throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
    if (backing.refCount == 1) {
        const auto dataAddr = reinterpret_cast<std::uintptr_t>(backing.data);
        if (state.buffer.offset > std::numeric_limits<std::uintptr_t>::max() - dataAddr ||
            !Writable(reinterpret_cast<void*>(dataAddr + state.buffer.offset), FixedHeaderSize))
            throw std::invalid_argument("RtpPacket::Parse requires writable buffer data");
    } else if (backing.size != 0 && !CheckReadable(backing.data, backing.size)) {
        throw std::invalid_argument("RtpPacket::Parse requires readable shared buffer data");
    }
    WebRtcRtpPacket cleared = state;
    cleared.marker = false;
    cleared.payloadType = 0;
    cleared.sequenceNumber = 0;
    cleared.timestamp = 0;
    cleared.ssrc = 0;
    cleared.payloadOffset = FixedHeaderSize;
    cleared.payloadSize = 0;
    cleared.paddingSize = 0;
    cleared.extensionsSize = 0;
    cleared.extensionEntries.end = cleared.extensionEntries.begin;
    std::array<std::uint8_t, FixedHeaderSize> header{};
    header[0] = RtpVersion << 6;
    if (backing.refCount != 1) {
        const std::size_t copiedSize = state.buffer.size;
        std::vector<std::uint8_t> existing;
        if (copiedSize != 0) {
            const auto dataAddr = reinterpret_cast<std::uintptr_t>(backing.data);
            if (state.buffer.offset > std::numeric_limits<std::uintptr_t>::max() - dataAddr ||
                !CheckReadable(reinterpret_cast<const void*>(dataAddr + state.buffer.offset), copiedSize))
                throw std::invalid_argument("RtpPacket::Parse requires readable shared buffer data");
            existing.resize(copiedSize);
            if (!CopyInBytes(existing.data(), reinterpret_cast<const void*>(dataAddr + state.buffer.offset), copiedSize))
                throw std::invalid_argument("RtpPacket::Parse requires readable shared buffer data");
        }
        WebRtcCopyOnWriteBuffer replacement{};
        _ZN3rtc17CopyOnWriteBufferC1Emm_nid_postfix(&replacement, copiedSize, capacity);
        if (copiedSize != 0)
            std::memcpy(replacement.buffer->data, existing.data(), copiedSize);
        std::memcpy(replacement.buffer->data, header.data(), FixedHeaderSize);
        if (FixedHeaderSize > copiedSize)
            replacement.buffer->size = FixedHeaderSize;
        cleared.buffer.buffer = replacement.buffer;
        cleared.buffer.offset = 0;
        cleared.buffer.size = FixedHeaderSize;
        bool published = false;
        try {
            published = CopyOut(packet, cleared);
        } catch (...) {
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            throw;
        }
        if (!published) {
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            throw std::invalid_argument("RtpPacket::Parse requires a writable packet object");
        }
        WebRtcCopyOnWriteBuffer oldBuffer = state.buffer;
        _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&oldBuffer);
        return;
    }
    auto* target = backing.data + cleared.buffer.offset;
    if (!CopyOutBytes(target, header.data(), FixedHeaderSize))
        throw std::invalid_argument("RtpPacket::Parse requires writable buffer data");
    if (FixedHeaderSize > cleared.buffer.size) {
        const std::size_t updatedSize = FixedHeaderSize + cleared.buffer.offset;
        if (!CopyOut(&cleared.buffer.buffer->size, updatedSize))
            throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
    }
    cleared.buffer.size = FixedHeaderSize;
    if (!CopyOut(packet, cleared))
        throw std::invalid_argument("RtpPacket::Parse requires a writable packet object");
}

bool ParseExtensions(WebRtcRtpPacket& packet, std::vector<WebRtcRtpExtensionInfo>& entries, const std::uint8_t* buffer, std::size_t size) {
    const std::size_t extensionOffset = packet.payloadOffset + 4;
    if (extensionOffset > size)
        return false;
    const auto profile = static_cast<std::uint16_t>(ReadBigEndian(buffer + packet.payloadOffset, 2));
    const std::size_t extensionsCapacity = ReadBigEndian(buffer + packet.payloadOffset + 2, 2) * std::size_t{4};
    if (extensionsCapacity > size - extensionOffset)
        return false;
    if (profile == OneByteExtensionProfileId || (profile & TwoByteExtensionProfileIdAppBitsFilter) == TwoByteExtensionProfileId) {
        const std::size_t headerLength = profile == OneByteExtensionProfileId ? OneByteExtensionHeaderLength : TwoByteExtensionHeaderLength;
        constexpr std::uint8_t PaddingByte = 0;
        constexpr int PaddingId = 0;
        constexpr int OneByteHeaderExtensionReservedId = 15;
        auto& extensionsSize = packet.extensionsSize;
        while (extensionsSize + headerLength < extensionsCapacity) {
            const std::uint8_t* header = buffer + extensionOffset + extensionsSize;
            if (header[0] == PaddingByte) {
                ++extensionsSize;
                continue;
            }
            int id;
            std::uint8_t length;
            if (profile == OneByteExtensionProfileId) {
                id = header[0] >> 4;
                length = 1 + (header[0] & 0xf);
                if (id == OneByteHeaderExtensionReservedId || (id == PaddingId && length != 1))
                    break;
            } else {
                id = header[0];
                length = header[1];
            }
            if (extensionsSize + headerLength + length > extensionsCapacity)
                break;
            auto& info = FindOrCreateExtensionInfo(entries, id);
            const std::size_t offset = extensionOffset + extensionsSize + headerLength;
            if (offset > std::numeric_limits<std::uint16_t>::max())
                break;
            info.offset = static_cast<std::uint16_t>(offset);
            info.length = length;
            extensionsSize += headerLength + length;
        }
    }
    packet.payloadOffset = extensionOffset + extensionsCapacity;
    return true;
}

bool ParseBuffer(WebRtcRtpPacket& packet, std::vector<WebRtcRtpExtensionInfo>& entries, const std::uint8_t* buffer, std::size_t size) {
    if (size < FixedHeaderSize)
        return false;
    const std::uint8_t version = buffer[0] >> 6;
    if (version != RtpVersion)
        return false;
    const bool hasPadding = (buffer[0] & 0x20) != 0;
    const bool hasExtension = (buffer[0] & 0x10) != 0;
    const std::uint8_t numberOfCsrcs = buffer[0] & 0x0f;
    packet.marker = (buffer[1] & 0x80) != 0;
    packet.payloadType = buffer[1] & 0x7f;
    packet.sequenceNumber = static_cast<std::uint16_t>(ReadBigEndian(buffer + 2, 2));
    packet.timestamp = ReadBigEndian(buffer + 4, 4);
    packet.ssrc = ReadBigEndian(buffer + 8, 4);
    if (size < FixedHeaderSize + numberOfCsrcs * 4)
        return false;
    packet.payloadOffset = FixedHeaderSize + numberOfCsrcs * 4;
    packet.extensionsSize = 0;
    entries.clear();
    if (hasExtension && !ParseExtensions(packet, entries, buffer, size))
        return false;
    if (hasPadding && packet.payloadOffset < size) {
        packet.paddingSize = buffer[size - 1];
        if (packet.paddingSize == 0)
            return false;
    } else {
        packet.paddingSize = 0;
    }
    if (packet.payloadOffset + packet.paddingSize > size)
        return false;
    packet.payloadSize = size - packet.payloadOffset - packet.paddingSize;
    return true;
}

void CommitParsedPacket(WebRtcRtpPacket* packet, const WebRtcRtpPacket& original, WebRtcRtpPacket& parsed,
                        const RefCountedBufferSnapshot& backing, std::size_t existingEntryCapacity,
                        const std::vector<WebRtcRtpExtensionInfo>& entries, const std::vector<std::uint8_t>& input) {
    const std::size_t size = input.size();
    const bool replaceBacking = !original.buffer.buffer || backing.refCount != 1;
    if (!replaceBacking) {
        if (!Writable(original.buffer.buffer, sizeof(WebRtcRefCountedBuffer)))
            throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
        if (size <= backing.capacity && !Writable(backing.data, size))
            throw std::invalid_argument("RtpPacket::Parse requires writable buffer data");
    } else if (original.buffer.buffer && !Writable(original.buffer.buffer, sizeof(WebRtcRefCountedBuffer))) {
        throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
    }

    WebRtcRtpExtensionInfo* grownEntries = nullptr;
    std::vector<WebRtcRtpExtensionInfo> savedEntries;
    bool reusedEntries = false;
    if (entries.size() > existingEntryCapacity) {
        std::size_t capacity = existingEntryCapacity;
        while (capacity < entries.size()) {
            const std::size_t doubled = capacity <= std::numeric_limits<std::size_t>::max() / 2 ? 2 * capacity : std::numeric_limits<std::size_t>::max();
            capacity = std::max<std::size_t>(capacity + 1, doubled);
        }
        if (capacity > std::numeric_limits<std::size_t>::max() / sizeof(WebRtcRtpExtensionInfo))
            throw std::invalid_argument("RtpPacket::Parse extension entry capacity overflow");
        grownEntries = static_cast<WebRtcRtpExtensionInfo*>(_Znwm_nid_postfix(capacity * sizeof(WebRtcRtpExtensionInfo)));
        if (!entries.empty())
            std::memcpy(grownEntries, entries.data(), entries.size() * sizeof(WebRtcRtpExtensionInfo));
        parsed.extensionEntries.begin = grownEntries;
        parsed.extensionEntries.end = grownEntries + entries.size();
        parsed.extensionEntries.capacityEnd = grownEntries + capacity;
    } else {
        reusedEntries = !entries.empty();
        if (reusedEntries) {
            savedEntries.resize(entries.size());
            if (!CopyInBytes(savedEntries.data(), original.extensionEntries.begin, entries.size() * sizeof(WebRtcRtpExtensionInfo)))
                throw std::invalid_argument("RtpPacket::Parse requires readable extension entries");
        }
        parsed.extensionEntries.begin = original.extensionEntries.begin;
        parsed.extensionEntries.end = original.extensionEntries.begin + entries.size();
        parsed.extensionEntries.capacityEnd = original.extensionEntries.capacityEnd;
    }

    auto freeGrownEntries = [&] {
        if (grownEntries) {
            _ZdlPv_nid_postfix(grownEntries);
            grownEntries = nullptr;
        }
    };

    auto restoreReusedEntries = [&] {
        if (reusedEntries)
            static_cast<void>(CopyOutBytes(original.extensionEntries.begin, savedEntries.data(), savedEntries.size() * sizeof(WebRtcRtpExtensionInfo)));
    };

    auto writeReusedEntries = [&]() -> bool {
        if (!reusedEntries) return true;
        return CopyOutBytes(original.extensionEntries.begin, entries.data(), entries.size() * sizeof(WebRtcRtpExtensionInfo));
    };

    if (replaceBacking) {
        const std::size_t capacity = original.buffer.buffer ? (backing.capacity - original.buffer.offset) : size;
        WebRtcCopyOnWriteBuffer replacement{};
        try {
            _ZN3rtc17CopyOnWriteBufferC1Emm_nid_postfix(&replacement, size, capacity);
        } catch (...) {
            freeGrownEntries();
            throw;
        }
        if (size != 0)
            std::memcpy(replacement.buffer->data, input.data(), size);
        parsed.buffer.buffer = replacement.buffer;
        parsed.buffer.offset = 0;
        parsed.buffer.size = size;
        bool entriesWritten = false;
        try {
            entriesWritten = writeReusedEntries();
        } catch (...) {
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            freeGrownEntries();
            throw;
        }
        if (!entriesWritten) {
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires writable extension entries");
        }
        bool published = false;
        try {
            published = CopyOut(packet, parsed);
        } catch (...) {
            restoreReusedEntries();
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            freeGrownEntries();
            throw;
        }
        if (!published) {
            restoreReusedEntries();
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&replacement);
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires a writable packet object");
        }
        if (original.buffer.buffer) {
            WebRtcCopyOnWriteBuffer oldBuffer = original.buffer;
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&oldBuffer);
        }
        if (grownEntries && original.extensionEntries.begin)
            _ZdlPv_nid_postfix(original.extensionEntries.begin);
        return;
    }

    if (size > backing.capacity) {
        const std::size_t half = backing.capacity / 2;
        const std::size_t expanded = backing.capacity <= std::numeric_limits<std::size_t>::max() - half ? backing.capacity + half : std::numeric_limits<std::size_t>::max();
        const std::size_t capacity = std::max(size, expanded);
        std::uint8_t* grownData = nullptr;
        try {
            grownData = static_cast<std::uint8_t*>(_Znam_nid_postfix(capacity));
        } catch (...) {
            freeGrownEntries();
            throw;
        }
        if (size != 0)
            std::memcpy(grownData, input.data(), size);
        parsed.buffer.offset = 0;
        parsed.buffer.size = size;
        bool entriesWritten = false;
        try {
            entriesWritten = writeReusedEntries();
        } catch (...) {
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw;
        }
        if (!entriesWritten) {
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires writable extension entries");
        }
        bool published = false;
        try {
            published = CopyOut(packet, parsed);
        } catch (...) {
            restoreReusedEntries();
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw;
        }
        if (!published) {
            restoreReusedEntries();
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires a writable packet object");
        }
        bool backingUpdated = false;
        try {
            backingUpdated = CopyOut(&original.buffer.buffer->data, grownData) &&
                CopyOut(&original.buffer.buffer->capacity, capacity) &&
                CopyOut(&original.buffer.buffer->size, size);
        } catch (...) {
            static_cast<void>(CopyOut(&original.buffer.buffer->data, backing.data));
            static_cast<void>(CopyOut(&original.buffer.buffer->capacity, backing.capacity));
            static_cast<void>(CopyOut(&original.buffer.buffer->size, backing.size));
            static_cast<void>(CopyOut(packet, original));
            restoreReusedEntries();
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw;
        }
        if (!backingUpdated) {
            static_cast<void>(CopyOut(&original.buffer.buffer->data, backing.data));
            static_cast<void>(CopyOut(&original.buffer.buffer->capacity, backing.capacity));
            static_cast<void>(CopyOut(&original.buffer.buffer->size, backing.size));
            static_cast<void>(CopyOut(packet, original));
            restoreReusedEntries();
            _ZdaPv_nid_postfix(grownData);
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
        }
        if (backing.data)
            _ZdaPv_nid_postfix(backing.data);
        if (grownEntries && original.extensionEntries.begin)
            _ZdlPv_nid_postfix(original.extensionEntries.begin);
        return;
    }

    std::vector<std::uint8_t> savedPayload;
    if (size != 0) {
        savedPayload.resize(size);
        if (!CopyInBytes(savedPayload.data(), backing.data, size)) {
            freeGrownEntries();
            throw std::invalid_argument("RtpPacket::Parse requires readable buffer data");
        }
    }
    auto restoreInPlace = [&] {
        if (size != 0)
            static_cast<void>(CopyOutBytes(backing.data, savedPayload.data(), size));
        static_cast<void>(CopyOut(&original.buffer.buffer->size, backing.size));
        restoreReusedEntries();
    };
    if (size != 0 && !CopyOutBytes(backing.data, input.data(), size)) {
        freeGrownEntries();
        throw std::invalid_argument("RtpPacket::Parse requires writable buffer data");
    }
    bool sizeUpdated = false;
    try {
        sizeUpdated = CopyOut(&original.buffer.buffer->size, size);
    } catch (...) {
        if (size != 0)
            static_cast<void>(CopyOutBytes(backing.data, savedPayload.data(), size));
        freeGrownEntries();
        throw;
    }
    if (!sizeUpdated) {
        if (size != 0)
            static_cast<void>(CopyOutBytes(backing.data, savedPayload.data(), size));
        freeGrownEntries();
        throw std::invalid_argument("RtpPacket::Parse requires a writable backing buffer");
    }
    bool entriesWritten = false;
    try {
        entriesWritten = writeReusedEntries();
    } catch (...) {
        if (size != 0)
            static_cast<void>(CopyOutBytes(backing.data, savedPayload.data(), size));
        static_cast<void>(CopyOut(&original.buffer.buffer->size, backing.size));
        freeGrownEntries();
        throw;
    }
    if (!entriesWritten) {
        if (size != 0)
            static_cast<void>(CopyOutBytes(backing.data, savedPayload.data(), size));
        static_cast<void>(CopyOut(&original.buffer.buffer->size, backing.size));
        freeGrownEntries();
        throw std::invalid_argument("RtpPacket::Parse requires writable extension entries");
    }
    parsed.buffer.offset = 0;
    parsed.buffer.size = size;
    bool published = false;
    try {
        published = CopyOut(packet, parsed);
    } catch (...) {
        restoreInPlace();
        freeGrownEntries();
        throw;
    }
    if (!published) {
        restoreInPlace();
        freeGrownEntries();
        throw std::invalid_argument("RtpPacket::Parse requires a writable packet object");
    }
    if (grownEntries && original.extensionEntries.begin)
        _ZdlPv_nid_postfix(original.extensionEntries.begin);
}

}

extern "C" {

bool APS5_VABI _ZN6webrtc9RtpPacket5ParseEPKhm_nid_postfix(WebRtcRtpPacket* packet, const std::uint8_t* buffer, std::size_t size) {
    if (!packet)
        throw std::invalid_argument("RtpPacket::Parse requires a packet object");
    if (!buffer && size >= FixedHeaderSize)
        throw std::invalid_argument("RtpPacket::Parse requires a buffer");
    WebRtcRtpPacket original{};
    if (!CopyIn(packet, original) || !Writable(packet, sizeof(*packet)))
        throw std::invalid_argument("RtpPacket::Parse requires a readable and writable packet object");
    RefCountedBufferSnapshot backing{};
    if (!ValidateBuffer(original.buffer, backing))
        throw std::invalid_argument("RtpPacket::Parse requires a valid packet buffer");
    std::size_t existingEntryCapacity = 0;
    if (!ValidateExtensionEntries(original.extensionEntries, existingEntryCapacity))
        throw std::invalid_argument("RtpPacket::Parse requires valid extension entries");
    std::vector<std::uint8_t> input;
    if (size != 0 && buffer != nullptr) {
        if (!ValidSpan(buffer, size) || !CheckReadable(buffer, size))
            throw std::invalid_argument("RtpPacket::Parse requires a readable buffer");
        input.resize(size);
        if (!CopyInBytes(input.data(), buffer, size))
            throw std::invalid_argument("RtpPacket::Parse requires a readable buffer");
    }
    WebRtcRtpPacket parsed = original;
    std::vector<WebRtcRtpExtensionInfo> entries;
    if (!ParseBuffer(parsed, entries, input.data(), input.size())) {
        Clear(packet, original, backing);
        return false;
    }
    CommitParsedPacket(packet, original, parsed, backing, existingEntryCapacity, entries, input);
    return true;
}

}
