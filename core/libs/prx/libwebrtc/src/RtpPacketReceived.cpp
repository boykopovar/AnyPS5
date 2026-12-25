/* Derived from modules/rtp_rtcp/source/rtp_packet_received.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/* Derived from modules/rtp_rtcp/source/rtp_packet.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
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
#include "prx/libc/libc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

namespace {

constexpr std::size_t FixedHeaderSize = 12;
constexpr std::size_t DefaultPacketSize = 1500;
constexpr std::uint8_t RtpVersion = 2;
constexpr std::size_t DeletingDestructorSlot = 1;
constexpr std::size_t RefCountOffset = 8;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

void RequireReadable(const void* source, std::size_t bytes, const char* message) {
    if (!bytes) return;
    ErrnoGuard guard;
    if (!source)
        throw std::invalid_argument(message);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes))
        throw std::invalid_argument(message);
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* message) {
    if (!bytes) return;
    RequireReadable(source, bytes, message);
    ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument(message);
}

class GuestWriteScope {
public:
    GuestWriteScope(void* pointer, std::size_t bytes, const char* message)
        : savedErrno(), guard(pointer ? pointer : nullptr, pointer ? bytes : 0) {
        if (!bytes) return;
        if (!pointer || !guard.Open() || !GuestWritable_nid_no_patch(pointer, bytes))
            throw std::invalid_argument(message);
    }
    GuestWriteScope(const GuestWriteScope&) = delete;
    GuestWriteScope& operator=(const GuestWriteScope&) = delete;

private:
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
};

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    return (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
#elif defined(__APPLE__)
    mach_vm_address_t region = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t objectName = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &objectName) != KERN_SUCCESS)
        return false;
    if (objectName != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), objectName);
    const auto target = reinterpret_cast<mach_vm_address_t>(address);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#else
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ', dash == std::string::npos ? 0 : dash + 1);
        if (dash == std::string::npos || space == std::string::npos || space + 3 >= line.size()) continue;
        const auto start = std::strtoull(line.c_str(), nullptr, 16);
        const auto end = std::strtoull(line.c_str() + dash + 1, nullptr, 16);
        if (target >= start && target < end)
            return line[space + 3] == 'x';
    }
    return false;
#endif
}

void* RefCountPointer(void* object, const char* message) {
    const auto base = reinterpret_cast<std::uintptr_t>(object);
    if (!object || RefCountOffset > std::numeric_limits<std::uintptr_t>::max() - base)
        throw std::invalid_argument(message);
    const std::uintptr_t refCountAddr = base + RefCountOffset;
    if (sizeof(std::int32_t) - 1 > std::numeric_limits<std::uintptr_t>::max() - refCountAddr ||
        refCountAddr % alignof(std::int32_t) != 0)
        throw std::invalid_argument(message);
    return reinterpret_cast<void*>(refCountAddr);
}

void RequireWritable(void* pointer, std::size_t bytes, const char* message) {
    GuestWriteScope scope(pointer, bytes, message);
}

void ValidateExtensionEntriesForDestroy(const WebRtcRtpPacketReceived& packetCopy, const char* message) {
    if (!packetCopy.extensionEntriesBegin) {
        if (packetCopy.extensionEntriesEnd || packetCopy.extensionEntriesCapacity)
            throw std::invalid_argument(message);
        return;
    }
    if (!packetCopy.extensionEntriesEnd || !packetCopy.extensionEntriesCapacity)
        throw std::invalid_argument(message);
    const auto beginAddr = reinterpret_cast<std::uintptr_t>(packetCopy.extensionEntriesBegin);
    const auto endAddr = reinterpret_cast<std::uintptr_t>(packetCopy.extensionEntriesEnd);
    const auto capAddr = reinterpret_cast<std::uintptr_t>(packetCopy.extensionEntriesCapacity);
    if (beginAddr % alignof(WebRtcRtpPacketExtensionInfo) != 0 ||
        endAddr < beginAddr || capAddr < endAddr || capAddr == beginAddr ||
        (endAddr - beginAddr) % sizeof(WebRtcRtpPacketExtensionInfo) != 0 ||
        (capAddr - beginAddr) % sizeof(WebRtcRtpPacketExtensionInfo) != 0)
        throw std::invalid_argument(message);
    const std::size_t capBytes = capAddr - beginAddr;
    RequireReadable(packetCopy.extensionEntriesBegin, capBytes, message);
    RequireWritable(packetCopy.extensionEntriesBegin, capBytes, message);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* message) {
    if (!bytes) return;
    GuestWriteScope scope(destination, bytes, message);
    ErrnoGuard guard;
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument(message);
}

using DeletingDestructor = void(APS5_VABI*)(void*);

std::atomic_ref<std::int32_t> RefCount(void* object) {
    const auto refCountAddr = reinterpret_cast<std::uintptr_t>(object) + RefCountOffset;
    return std::atomic_ref<std::int32_t>(*reinterpret_cast<std::int32_t*>(refCountAddr));
}

void ValidateAdditionalDataDestructor(void* data, const void*& destructorEntry, const char* message) {
    if (destructorEntry) return;
    const void* const* vtable = nullptr;
    CopyIn(&vtable, data, sizeof(vtable), message);
    if (!vtable)
        throw std::invalid_argument(message);
    const auto vtableAddr = reinterpret_cast<std::uintptr_t>(vtable);
    constexpr std::size_t slotOffset = DeletingDestructorSlot * sizeof(void*);
    if (slotOffset > std::numeric_limits<std::uintptr_t>::max() - vtableAddr)
        throw std::invalid_argument(message);
    CopyIn(&destructorEntry, reinterpret_cast<const void*>(vtableAddr + slotOffset), sizeof(destructorEntry), message);
    if (!IsExecutableAddress(destructorEntry))
        throw std::invalid_argument(message);
}

struct BackingSnapshot {
    std::size_t size;
    std::size_t capacity;
    std::uint8_t* data;
    int refCount;
};
static_assert(sizeof(BackingSnapshot) == sizeof(WebRtcRefCountedBuffer));

struct BufferGuard {
    WebRtcCopyOnWriteBuffer* buffer = nullptr;
    ~BufferGuard() {
        if (buffer)
            _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(buffer);
    }
    void Release() { buffer = nullptr; }
};

struct EntriesGuard {
    WebRtcRtpPacketExtensionInfo* entries = nullptr;
    ~EntriesGuard() {
        if (entries)
            _ZdlPv_nid_postfix(entries);
    }
    void Release() { entries = nullptr; }
};

}

extern "C" {

void APS5_VABI _ZN6webrtc17RtpPacketReceivedC1EPKNS_21RtpHeaderExtensionMapENS_9TimestampE_nid_postfix(
    WebRtcRtpPacketReceived* packet, const WebRtcRtpHeaderExtensionMap* extensions, std::int64_t arrivalTimeUs) {
    if (!packet)
        throw std::invalid_argument("RtpPacketReceived constructor requires an object");
    RequireWritable(packet, sizeof(*packet), "RtpPacketReceived constructor requires a writable guest packet pointer");
    WebRtcRtpHeaderExtensionMap hostExtensions{};
    if (extensions)
        CopyIn(&hostExtensions, extensions, sizeof(hostExtensions), "RtpPacketReceived constructor requires a readable guest extensions pointer");
    WebRtcRtpPacketReceived staged{};
    staged.extensions = hostExtensions;
    staged.payloadOffset = FixedHeaderSize;
    staged.arrivalTimeUs = arrivalTimeUs;
    _ZN3rtc17CopyOnWriteBufferC1Emm_nid_postfix(&staged.buffer, FixedHeaderSize, DefaultPacketSize);
    BufferGuard bufferGuard{&staged.buffer};
    std::uint8_t header[FixedHeaderSize]{};
    header[0] = RtpVersion << 6;
    CopyOut(staged.buffer.buffer->data, header, FixedHeaderSize, "RtpPacketReceived constructor requires a writable buffer");
    CopyOut(packet, &staged, sizeof(staged), "RtpPacketReceived constructor requires a writable guest packet pointer");
    bufferGuard.Release();
}

void APS5_VABI _ZN6webrtc17RtpPacketReceivedC1ERKS0__nid_postfix(WebRtcRtpPacketReceived* packet, const WebRtcRtpPacketReceived* other) {
    if (!packet || !other)
        throw std::invalid_argument("RtpPacketReceived copy constructor requires objects");
    const char* unreadable = "RtpPacketReceived copy constructor requires readable objects";
    const char* unwritable = "RtpPacketReceived copy constructor requires a writable object";
    WebRtcRtpPacketReceived otherCopy{};
    CopyIn(&otherCopy, other, sizeof(otherCopy), unreadable);

    std::vector<WebRtcRtpPacketExtensionInfo> entriesSnapshot;
    if (otherCopy.extensionEntriesBegin != otherCopy.extensionEntriesEnd) {
        const auto beginAddr = reinterpret_cast<std::uintptr_t>(otherCopy.extensionEntriesBegin);
        const auto endAddr = reinterpret_cast<std::uintptr_t>(otherCopy.extensionEntriesEnd);
        if (!otherCopy.extensionEntriesBegin || !otherCopy.extensionEntriesEnd || endAddr < beginAddr
            || (endAddr - beginAddr) % sizeof(WebRtcRtpPacketExtensionInfo) != 0)
            throw std::invalid_argument(unreadable);
        const std::size_t bytes = endAddr - beginAddr;
        RequireReadable(otherCopy.extensionEntriesBegin, bytes, unreadable);
        entriesSnapshot.resize(bytes / sizeof(WebRtcRtpPacketExtensionInfo));
        CopyIn(entriesSnapshot.data(), otherCopy.extensionEntriesBegin, bytes, unreadable);
    }

    RequireWritable(packet, sizeof(*packet), unwritable);
    std::optional<GuestWriteScope> bufferWrite;
    if (otherCopy.buffer.buffer)
        bufferWrite.emplace(otherCopy.buffer.buffer, sizeof(*otherCopy.buffer.buffer), unwritable);
    std::optional<GuestWriteScope> additionalDataWrite;
    if (otherCopy.additionalData) {
        void* refPtr = RefCountPointer(otherCopy.additionalData, unwritable);
        RequireReadable(refPtr, sizeof(std::int32_t), unwritable);
        additionalDataWrite.emplace(refPtr, sizeof(std::int32_t), unwritable);
    }

    WebRtcRtpPacketReceived staged = otherCopy;
    staged.extensionEntriesBegin = nullptr;
    staged.extensionEntriesEnd = nullptr;
    staged.extensionEntriesCapacity = nullptr;
    EntriesGuard entriesGuard;
    if (!entriesSnapshot.empty()) {
        const std::size_t bytes = entriesSnapshot.size() * sizeof(WebRtcRtpPacketExtensionInfo);
        staged.extensionEntriesBegin = static_cast<WebRtcRtpPacketExtensionInfo*>(_Znwm_nid_postfix(bytes));
        entriesGuard.entries = staged.extensionEntriesBegin;
        CopyOut(staged.extensionEntriesBegin, entriesSnapshot.data(), bytes, unwritable);
        staged.extensionEntriesEnd = staged.extensionEntriesBegin + entriesSnapshot.size();
        staged.extensionEntriesCapacity = staged.extensionEntriesEnd;
    }
    _ZN3rtc17CopyOnWriteBufferC1ERKS0__nid_postfix(&staged.buffer, &otherCopy.buffer);
    BufferGuard bufferGuard{&staged.buffer};
    if (staged.additionalData) {
        auto refCount = RefCount(staged.additionalData);
        std::int32_t expected = refCount.load(std::memory_order_acquire);
        for (;;) {
            if (expected <= 0 || expected == std::numeric_limits<std::int32_t>::max())
                throw std::invalid_argument(unwritable);
            if (refCount.compare_exchange_weak(expected, expected + 1, std::memory_order_acq_rel, std::memory_order_acquire))
                break;
        }
    }
    try {
        CopyOut(packet, &staged, sizeof(staged), unwritable);
    } catch (...) {
        if (staged.additionalData)
            RefCount(staged.additionalData).fetch_sub(1, std::memory_order_relaxed);
        throw;
    }
    bufferGuard.Release();
    entriesGuard.Release();
}

void APS5_VABI _ZN6webrtc17RtpPacketReceivedD1Ev_nid_postfix(WebRtcRtpPacketReceived* packet) {
    if (!packet)
        throw std::invalid_argument("RtpPacketReceived destructor requires an object");
    const char* badPacket = "RtpPacketReceived destructor requires a readable and writable object";
    WebRtcRtpPacketReceived packetCopy{};
    CopyIn(&packetCopy, packet, sizeof(packetCopy), badPacket);
    GuestWriteScope packetWrite(packet, sizeof(*packet), badPacket);
    std::optional<GuestWriteScope> bufferWrite;
    if (auto* backing = packetCopy.buffer.buffer) {
        if (reinterpret_cast<std::uintptr_t>(backing) % alignof(WebRtcRefCountedBuffer) != 0)
            throw std::invalid_argument(badPacket);
        bufferWrite.emplace(backing, sizeof(*backing), badPacket);
        BackingSnapshot snap{};
        CopyIn(&snap, backing, sizeof(snap), badPacket);
        if (snap.refCount <= 0 || snap.size > snap.capacity)
            throw std::invalid_argument(badPacket);
        if (snap.capacity > 0) {
            if (!snap.data)
                throw std::invalid_argument(badPacket);
            RequireReadable(snap.data, snap.capacity, badPacket);
            RequireWritable(snap.data, snap.capacity, badPacket);
        } else if (snap.data != nullptr) {
            throw std::invalid_argument(badPacket);
        }
    }
    const void* destructorEntry = nullptr;
    if (void* data = packetCopy.additionalData) {
        void* refPtr = RefCountPointer(data, badPacket);
        GuestWriteScope refWrite(refPtr, sizeof(std::int32_t), badPacket);
        const std::int32_t observed = RefCount(data).load(std::memory_order_acquire);
        if (observed <= 0)
            throw std::invalid_argument(badPacket);
        if (observed == 1)
            ValidateAdditionalDataDestructor(data, destructorEntry, badPacket);
    }
    ValidateExtensionEntriesForDestroy(packetCopy, badPacket);
    _ZN3rtc17CopyOnWriteBufferD1Ev_nid_postfix(&packetCopy.buffer);
    bufferWrite.reset();
    const WebRtcCopyOnWriteBuffer emptyBuffer{};
    {
        ErrnoGuard guard;
        GuestCopyOut_nid_no_patch(
            reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(packet) + offsetof(WebRtcRtpPacketReceived, buffer)),
            &emptyBuffer, sizeof(emptyBuffer));
    }
    if (void* data = packetCopy.additionalData) {
        void* refPtr = RefCountPointer(data, badPacket);
        bool shouldDelete = false;
        {
            GuestWriteScope refWrite(refPtr, sizeof(std::int32_t), badPacket);
            auto refCount = RefCount(data);
            std::int32_t expected = refCount.load(std::memory_order_acquire);
            for (;;) {
                if (expected <= 0)
                    throw std::invalid_argument(badPacket);
                if (expected == 1) {
                    ValidateAdditionalDataDestructor(data, destructorEntry, badPacket);
                    if (refCount.compare_exchange_weak(expected, 0, std::memory_order_acq_rel, std::memory_order_acquire)) {
                        shouldDelete = true;
                        break;
                    }
                } else {
                    if (refCount.compare_exchange_weak(expected, expected - 1, std::memory_order_acq_rel, std::memory_order_acquire))
                        break;
                }
            }
        }
        void* cleared = nullptr;
        {
            ErrnoGuard guard;
            GuestCopyOut_nid_no_patch(
                reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(packet) + offsetof(WebRtcRtpPacketReceived, additionalData)),
                &cleared, sizeof(cleared));
        }
        if (shouldDelete)
            reinterpret_cast<DeletingDestructor>(const_cast<void*>(destructorEntry))(data);
    }
    if (packetCopy.extensionEntriesBegin) {
        WebRtcRtpPacketExtensionInfo* nullEntry = nullptr;
        bool clearedEntries = false;
        {
            ErrnoGuard guard;
            clearedEntries =
                GuestCopyOut_nid_no_patch(
                    reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(packet) + offsetof(WebRtcRtpPacketReceived, extensionEntriesBegin)),
                    &nullEntry, sizeof(nullEntry)) &&
                GuestCopyOut_nid_no_patch(
                    reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(packet) + offsetof(WebRtcRtpPacketReceived, extensionEntriesEnd)),
                    &nullEntry, sizeof(nullEntry)) &&
                GuestCopyOut_nid_no_patch(
                    reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(packet) + offsetof(WebRtcRtpPacketReceived, extensionEntriesCapacity)),
                    &nullEntry, sizeof(nullEntry));
        }
        if (!clearedEntries)
            throw std::invalid_argument(badPacket);
        _ZdlPv_nid_postfix(packetCopy.extensionEntriesBegin);
    }
}

}
