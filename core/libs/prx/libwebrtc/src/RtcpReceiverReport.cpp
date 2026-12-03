/* Derived from modules/rtp_rtcp/source/rtcp_packet/receiver_report.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/* Derived from modules/rtp_rtcp/source/rtcp_packet/report_block.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2015 The WebRTC project authors. All Rights Reserved.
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
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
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
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

namespace {

constexpr std::size_t HeaderLength = 4;
constexpr std::size_t ReceiverReportBaseLength = 4;
constexpr std::size_t ReportBlockLength = 24;
constexpr std::size_t MaxReportBlocks = 0x1f;
constexpr std::size_t BigAllocationBytes = 0x1000;
constexpr std::size_t BigAllocationPadding = 0x27;
constexpr std::uintptr_t BigAllocationAlignment = 0x20;
constexpr std::uint8_t PacketType = 201;
constexpr std::size_t BlockLengthSlot = 2;

using PacketReady = void (APS5_VABI*)(void* function, const std::uint8_t* data, std::size_t size);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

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

bool CopyInVtableSlot(const void* vtable, std::size_t slot, const void*& out) {
    if (!vtable) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(vtable);
    if (slot > std::numeric_limits<std::uintptr_t>::max() / sizeof(void*)) return false;
    const std::size_t offset = slot * sizeof(void*);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
    return CopyIn(reinterpret_cast<const void*>(base + offset), out);
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto mapping = HostMapping::Find(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)),
        "ReceiverReport::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("ReceiverReport::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

bool OwnedHeapAllocation(const void* pointer, std::size_t minimumBytes) {
    if (!pointer) return false;
    const ErrnoGuard savedErrno;
    return ApplicationHeapOwns_nid_no_patch(pointer, minimumBytes);
}

bool TryBlockSpan(const WebRtcRtcpReportBlock* begin, const WebRtcRtcpReportBlock* end, std::size_t& count) {
    if (!begin && !end) {
        count = 0;
        return true;
    }
    if (!begin || !end) return false;
    const auto beginAddr = reinterpret_cast<std::uintptr_t>(begin);
    const auto endAddr = reinterpret_cast<std::uintptr_t>(end);
    if (endAddr < beginAddr) return false;
    const std::size_t bytes = endAddr - beginAddr;
    if (bytes % sizeof(WebRtcRtcpReportBlock) != 0) return false;
    count = bytes / sizeof(WebRtcRtcpReportBlock);
    return true;
}

void WriteBigEndian(std::uint8_t* bytes, std::uint32_t value) {
    bytes[0] = static_cast<std::uint8_t>(value >> 24);
    bytes[1] = static_cast<std::uint8_t>(value >> 16);
    bytes[2] = static_cast<std::uint8_t>(value >> 8);
    bytes[3] = static_cast<std::uint8_t>(value);
}

void WriteReportBlock(std::uint8_t* bytes, const WebRtcRtcpReportBlock& block) {
    const auto cumulativeLost = static_cast<std::uint32_t>(block.cumulativeLost);
    WriteBigEndian(bytes, block.sourceSsrc);
    bytes[4] = block.fractionLost;
    bytes[5] = static_cast<std::uint8_t>(cumulativeLost >> 16);
    bytes[6] = static_cast<std::uint8_t>(cumulativeLost >> 8);
    bytes[7] = static_cast<std::uint8_t>(cumulativeLost);
    WriteBigEndian(bytes + 8, block.extendedHighSeqNum);
    WriteBigEndian(bytes + 12, block.jitter);
    WriteBigEndian(bytes + 16, block.lastSr);
    WriteBigEndian(bytes + 20, block.delaySinceLastSr);
}

std::size_t APS5_VABI ReceiverReportBlockLength_nid_no_patch(const WebRtcRtcpReceiverReport* report) {
    WebRtcRtcpReceiverReport state{};
    std::size_t count = 0;
    if (!report || !CopyIn(report, state) || !TryBlockSpan(state.reportBlocksBegin, state.reportBlocksEnd, count))
        throw std::invalid_argument("ReceiverReport::BlockLength requires a valid report object");
    constexpr std::size_t baseLength = HeaderLength + ReceiverReportBaseLength;
    if (count > (std::numeric_limits<std::size_t>::max() - baseLength) / ReportBlockLength)
        throw std::invalid_argument("ReceiverReport::BlockLength report block count overflow");
    return baseLength + count * ReportBlockLength;
}

std::size_t BlockLength(const WebRtcRtcpReceiverReport* report, const void* vtable) {
    const void* entry = nullptr;
    if (!CopyInVtableSlot(vtable, BlockLengthSlot, entry) || !IsExecutableAddress(entry))
        throw std::invalid_argument("ReceiverReport::Create requires a valid vtable");
    using Function = std::size_t (APS5_VABI*)(const WebRtcRtcpReceiverReport*);
    return reinterpret_cast<Function>(const_cast<void*>(entry))(report);
}

bool APS5_VABI ReceiverReportCreate_nid_no_patch(const WebRtcRtcpReceiverReport* report, std::uint8_t* packet, std::size_t* index, std::size_t maxLength, void* function, PacketReady call) {
    if (report == nullptr || packet == nullptr || index == nullptr)
        throw std::invalid_argument("ReceiverReport::Create requires a report, packet buffer, and index");
    WebRtcRtcpReceiverReport state{};
    std::size_t count = 0;
    if (!CopyIn(report, state) || !state.vtable || !TryBlockSpan(state.reportBlocksBegin, state.reportBlocksEnd, count))
        throw std::invalid_argument("ReceiverReport::Create requires a readable report object");
    if (count > MaxReportBlocks)
        throw std::invalid_argument("ReceiverReport::Create holds more report blocks than the header can count");
    std::vector<WebRtcRtcpReportBlock> blocks(count);
    if (count != 0 && !CopyInBytes(blocks.data(), state.reportBlocksBegin, count * sizeof(WebRtcRtcpReportBlock)))
        throw std::invalid_argument("ReceiverReport::Create requires readable report blocks");
    std::size_t currentIndex = 0;
    if (!CopyIn(index, currentIndex) || !Writable(index, sizeof(*index)))
        throw std::invalid_argument("ReceiverReport::Create requires a readable and writable index");
    std::size_t blockLength = BlockLength(report, state.vtable);
    while (blockLength > maxLength || currentIndex > maxLength - blockLength) {
        if (currentIndex == 0)
            return false;
        if (!call || !IsExecutableAddress(reinterpret_cast<const void*>(call)))
            throw std::invalid_argument("ReceiverReport::Create needs a valid callback to send a full buffer");
        if (!CheckReadable(packet, currentIndex))
            throw std::invalid_argument("ReceiverReport::Create requires a readable packet buffer");
        call(function, packet, currentIndex);
        currentIndex = 0;
        if (!CopyOut(index, currentIndex))
            throw std::invalid_argument("ReceiverReport::Create requires a writable index");
        blockLength = BlockLength(report, state.vtable);
    }
    if (blockLength < HeaderLength)
        throw std::invalid_argument("ReceiverReport::Create received an invalid block length");
    const std::size_t encodedSize = HeaderLength + ReceiverReportBaseLength + count * ReportBlockLength;
    if (encodedSize > maxLength || currentIndex > maxLength - encodedSize)
        throw std::invalid_argument("ReceiverReport::Create packet buffer is too small");
    const auto packetAddr = reinterpret_cast<std::uintptr_t>(packet);
    if (currentIndex > std::numeric_limits<std::uintptr_t>::max() - packetAddr)
        throw std::invalid_argument("ReceiverReport::Create packet offset overflow");
    auto* destination = reinterpret_cast<std::uint8_t*>(packetAddr + currentIndex);
    if (!Writable(destination, encodedSize) || !Writable(index, sizeof(*index)))
        throw std::invalid_argument("ReceiverReport::Create requires writable packet buffer and index");
    std::vector<std::uint8_t> encoded(encodedSize);
    const std::size_t words = (blockLength - HeaderLength) / 4;
    encoded[0] = static_cast<std::uint8_t>((2 << 6) | count);
    encoded[1] = PacketType;
    encoded[2] = static_cast<std::uint8_t>((words >> 8) & 0xff);
    encoded[3] = static_cast<std::uint8_t>(words & 0xff);
    WriteBigEndian(encoded.data() + HeaderLength, state.senderSsrc);
    std::size_t offset = HeaderLength + ReceiverReportBaseLength;
    for (const WebRtcRtcpReportBlock& block : blocks) {
        WriteReportBlock(encoded.data() + offset, block);
        offset += ReportBlockLength;
    }
    if (!CopyOutBytes(destination, encoded.data(), encoded.size()))
        throw std::invalid_argument("ReceiverReport::Create requires a writable packet buffer");
    const std::size_t nextIndex = currentIndex + encoded.size();
    if (!CopyOut(index, nextIndex))
        throw std::invalid_argument("ReceiverReport::Create requires a writable index");
    return true;
}

void APS5_VABI DestroyReceiverReport_nid_no_patch(WebRtcRtcpReceiverReport* report) {
    WebRtcRtcpReceiverReport state{};
    std::size_t usedCount = 0;
    std::size_t capacityCount = 0;
    if (!report || !CopyIn(report, state) || !Writable(report, sizeof(*report)) ||
        !TryBlockSpan(state.reportBlocksBegin, state.reportBlocksEnd, usedCount) ||
        !TryBlockSpan(state.reportBlocksBegin, state.reportBlocksCapacity, capacityCount) ||
        usedCount > capacityCount)
        throw std::invalid_argument("ReceiverReport destructor requires a valid report object");
    if (capacityCount > std::numeric_limits<std::size_t>::max() / sizeof(WebRtcRtcpReportBlock))
        throw std::invalid_argument("ReceiverReport destructor report block capacity overflow");
    const std::size_t capacity = capacityCount * sizeof(WebRtcRtcpReportBlock);
    void* releaseTarget = state.reportBlocksBegin;
    if (state.reportBlocksBegin) {
        if (capacity >= BigAllocationBytes) {
            const auto storageAddr = reinterpret_cast<std::uintptr_t>(state.reportBlocksBegin);
            if (storageAddr % BigAllocationAlignment != 0 || storageAddr < sizeof(void*))
                throw std::invalid_argument("ReceiverReport destructor requires aligned large report block storage");
            void* rawStorage = nullptr;
            if (!CopyIn(reinterpret_cast<const void*>(storageAddr - sizeof(void*)), rawStorage) || !rawStorage)
                throw std::invalid_argument("ReceiverReport destructor requires readable allocation header");
            const auto rawAddr = reinterpret_cast<std::uintptr_t>(rawStorage);
            if (rawAddr > std::numeric_limits<std::uintptr_t>::max() - BigAllocationPadding ||
                ((rawAddr + BigAllocationPadding) & ~(BigAllocationAlignment - 1)) != storageAddr ||
                capacity > std::numeric_limits<std::size_t>::max() - BigAllocationPadding)
                throw std::invalid_argument("ReceiverReport destructor requires a valid large allocation back-pointer");
            const std::size_t allocationBytes = capacity + BigAllocationPadding;
            if (!OwnedHeapAllocation(rawStorage, allocationBytes) || !Writable(rawStorage, allocationBytes))
                throw std::invalid_argument("ReceiverReport destructor requires owned writable large report block storage");
            releaseTarget = rawStorage;
        } else if (!OwnedHeapAllocation(state.reportBlocksBegin, capacity) ||
            !Writable(state.reportBlocksBegin, capacity != 0 ? capacity : std::size_t{1})) {
            throw std::invalid_argument("ReceiverReport destructor requires owned writable report block storage");
        }
    }
    WebRtcRtcpReceiverReport cleared = state;
    cleared.reportBlocksBegin = nullptr;
    cleared.reportBlocksEnd = nullptr;
    cleared.reportBlocksCapacity = nullptr;
    if (!CopyOut(report, cleared))
        throw std::invalid_argument("ReceiverReport destructor requires a writable report object");
    if (releaseTarget)
        free_nid_postfix(releaseTarget);
}

void APS5_VABI DeleteReceiverReport_nid_no_patch(WebRtcRtcpReceiverReport* report) {
    if (!report || !OwnedHeapAllocation(report, sizeof(*report)))
        throw std::invalid_argument("ReceiverReport deleting destructor requires an owned report object");
    DestroyReceiverReport_nid_no_patch(report);
    _ZdlPv_nid_postfix(report);
}

void* const Vtable[] = {
    nullptr, nullptr,
    reinterpret_cast<void*>(&DestroyReceiverReport_nid_no_patch),
    reinterpret_cast<void*>(&DeleteReceiverReport_nid_no_patch),
    reinterpret_cast<void*>(&ReceiverReportBlockLength_nid_no_patch),
    reinterpret_cast<void*>(&ReceiverReportCreate_nid_no_patch),
};

}

extern "C" {

void APS5_VABI _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(WebRtcRtcpReceiverReport* report) {
    if (!report)
        throw std::invalid_argument("ReceiverReport constructor requires a packet object");
    WebRtcRtcpReceiverReport init{};
    init.vtable = Vtable + 2;
    init.senderSsrc = 0;
    init.reportBlocksBegin = nullptr;
    init.reportBlocksEnd = nullptr;
    init.reportBlocksCapacity = nullptr;
    if (!CopyOut(report, init))
        throw std::invalid_argument("ReceiverReport constructor requires a writable packet object");
}

}
