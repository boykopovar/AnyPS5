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

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#else
#include <fstream>
#include <string>
#endif

namespace {

constexpr std::size_t BlockLengthSlot = 2;
constexpr std::size_t CreateSlot = 3;

using PacketReady = void (APS5_VABI*)(void* function, const std::uint8_t* data, std::size_t size);
using BlockLengthFunction = std::size_t (APS5_VABI*)(const void* packet);
using CreateFunction = bool (APS5_VABI*)(const void* packet, std::uint8_t* buffer, std::size_t* index, std::size_t maxLength, void* function, PacketReady call);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t bytes) : guard(address, bytes) {
        ok = address != nullptr && guard.Open() && GuestWritable_nid_no_patch(address, bytes);
    }
};

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (!source) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    const GuestWriteScope scope(destination, sizeof(T));
    return scope.ok && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

bool CopyInVtableSlot(const void* vtable, std::size_t slot, const void*& out) {
    if (!vtable) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(vtable);
    if (slot > std::numeric_limits<std::uintptr_t>::max() / sizeof(void*)) return false;
    const std::size_t offset = slot * sizeof(void*);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
    const std::uintptr_t address = base + offset;
    if (sizeof(void*) - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    return CopyIn(reinterpret_cast<const void*>(address), out);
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
#else
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space <= dash + 1) continue;
        char* endFirst = nullptr;
        char* endSecond = nullptr;
        const auto start = std::strtoull(line.c_str(), &endFirst, 16);
        const auto end = std::strtoull(line.c_str() + dash + 1, &endSecond, 16);
        if (endFirst != line.c_str() + dash || endSecond != line.c_str() + space) continue;
        if (target < start || target >= end) continue;
        return space + 3 < line.size() && line[space + 3] == 'x';
    }
    return false;
#endif
}

struct ArrayGuard {
    std::uint8_t* data = nullptr;
    ~ArrayGuard() noexcept {
        if (data) {
            try {
                _ZdaPv_nid_postfix(data);
            } catch (...) {
            }
        }
    }
    void Release() noexcept { data = nullptr; }
};

}

extern "C" {

WebRtcBuffer* APS5_VABI _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(WebRtcBuffer* result, const void* packet) {
    if (!result || !packet)
        throw std::invalid_argument("RtcpPacket::Build requires a result and a packet");
    {
        const GuestWriteScope resultWrite(result, sizeof(*result));
        if (!resultWrite.ok)
            throw std::invalid_argument("RtcpPacket::Build requires a writable result");
    }
    const void* vtable = nullptr;
    if (!CopyIn(packet, vtable) || !vtable)
        throw std::invalid_argument("RtcpPacket::Build requires a readable packet vtable");
    const void* blockLengthEntry = nullptr;
    const void* createEntry = nullptr;
    if (!CopyInVtableSlot(vtable, BlockLengthSlot, blockLengthEntry) ||
        !CopyInVtableSlot(vtable, CreateSlot, createEntry) ||
        !IsExecutableAddress(blockLengthEntry) ||
        !IsExecutableAddress(createEntry))
        throw std::invalid_argument("RtcpPacket::Build requires BlockLength and Create virtual functions");
    const std::size_t size = reinterpret_cast<BlockLengthFunction>(const_cast<void*>(blockLengthEntry))(packet);
    ArrayGuard dataGuard{size != 0 ? static_cast<std::uint8_t*>(_Znam_nid_postfix(size)) : nullptr};
    std::size_t length = 0;
    reinterpret_cast<CreateFunction>(const_cast<void*>(createEntry))(packet, dataGuard.data, &length, size, nullptr, nullptr);
    const WebRtcBuffer staged{size, size, dataGuard.data};
    if (!CopyOut(result, staged))
        throw std::invalid_argument("RtcpPacket::Build requires a writable result");
    dataGuard.Release();
    return result;
}

}
