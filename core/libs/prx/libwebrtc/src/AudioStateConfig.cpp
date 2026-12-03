/*
 *  Copyright (c) 2018 The WebRTC project authors. All Rights Reserved.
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
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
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
#include <fstream>
#endif

namespace {

constexpr std::size_t ReleaseSlot = 1;

using ReleaseFunction = int (APS5_VABI*)(const void*);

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

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (!ValidSpan(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    if (!ValidSpan(destination, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, sizeof(T));
    return write.Open() && GuestWritable_nid_no_patch(destination, sizeof(T)) &&
        GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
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
#elif defined(__EMSCRIPTEN__)
    return true;
#else
    NotImplemented_nid_no_patch("AudioState::Config::IsExecutableAddress");
#endif
}

ReleaseFunction ResolveRelease(const void* object) {
    if (!object) return nullptr;
    const void* vtable = nullptr;
    if (!CopyIn(object, vtable) || !vtable)
        throw std::invalid_argument("AudioState::Config destructor: unreadable reference object");
    const void* releaseEntry = nullptr;
    if (!CopyInVtableSlot(vtable, ReleaseSlot, releaseEntry) || !IsExecutableAddress(releaseEntry))
        throw std::invalid_argument("AudioState::Config destructor: invalid reference vtable");
    return reinterpret_cast<ReleaseFunction>(const_cast<void*>(releaseEntry));
}

}

extern "C" {

void APS5_VABI _ZN6webrtc10AudioState6ConfigC1Ev_nid_postfix(WebRtcAudioStateConfig* config) {
    if (!config)
        throw std::invalid_argument("AudioState::Config constructor requires a config");
    const WebRtcAudioStateConfig empty{};
    if (!CopyOut(config, empty))
        throw std::invalid_argument("AudioState::Config constructor: unwritable config");
}

void APS5_VABI _ZN6webrtc10AudioState6ConfigD1Ev_nid_postfix(WebRtcAudioStateConfig* config) {
    if (!config)
        throw std::invalid_argument("AudioState::Config destructor requires a config");
    WebRtcAudioStateConfig copy{};
    if (!CopyIn(config, copy))
        throw std::invalid_argument("AudioState::Config destructor: unreadable config");
    const std::array<void*, 4> objects{
        copy.asyncAudioProcessingFactory,
        copy.audioDeviceModule,
        copy.audioProcessing,
        copy.audioMixer,
    };
    std::array<std::pair<void*, ReleaseFunction>, 4> pending{};
    std::size_t count = 0;
    for (void* object : objects) {
        if (!object) continue;
        pending[count++] = {object, ResolveRelease(object)};
    }
    for (std::size_t index = 0; index < count; ++index) {
        pending[index].second(pending[index].first);
    }
}

}
