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

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/video/video_frame_buffer.cc */
/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/video/i420_buffer.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include "libyuv/scale.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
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
constexpr std::size_t WidthSlot = 5;
constexpr std::size_t HeightSlot = 6;
constexpr std::size_t ToI420Slot = 7;
constexpr std::size_t StrideYSlot = 14;
constexpr std::size_t StrideUSlot = 15;
constexpr std::size_t StrideVSlot = 16;
constexpr std::size_t DataYSlot = 17;
constexpr std::size_t DataUSlot = 18;
constexpr std::size_t DataVSlot = 19;
constexpr int MaximumCropDimension = 32767;

using ToI420 = void** (APS5_VABI*)(void** result, void* buffer);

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

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (!ValidSpan(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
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
    NotImplemented_nid_no_patch("VideoFrameBuffer::CropAndScale::IsExecutableAddress");
#endif
}

const void* ResolveSlot(const void* object, std::size_t slot) {
    const void* vtable = nullptr;
    if (!CopyIn(object, vtable) || !vtable)
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a buffer with a vtable");
    const void* entry = nullptr;
    if (!CopyInVtableSlot(vtable, slot, entry) || !IsExecutableAddress(entry))
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a valid vtable entry");
    return entry;
}

template<typename TResult>
TResult Call(const void* object, std::size_t slot) {
    const void* entry = ResolveSlot(object, slot);
    return reinterpret_cast<TResult (APS5_VABI*)(const void*)>(const_cast<void*>(entry))(object);
}

bool AddSignedOffset(std::uintptr_t base, std::int64_t delta, std::uintptr_t& out) {
    if (delta >= 0) {
        const auto offset = static_cast<std::uint64_t>(delta);
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        out = base + static_cast<std::uintptr_t>(offset);
        return true;
    }
    const auto magnitude = static_cast<std::uint64_t>(-(delta + 1)) + 1u;
    if (magnitude > base) return false;
    out = base - static_cast<std::uintptr_t>(magnitude);
    return true;
}

const std::uint8_t* ValidatePlane(const std::uint8_t* data, int stride, int offsetX, int offsetY, std::int64_t width, std::int64_t rows) {
    if (!data || width <= 0 || rows <= 0 || stride == std::numeric_limits<int>::min())
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires readable source planes");
    const auto base = reinterpret_cast<std::uintptr_t>(data);
    std::uintptr_t origin = 0;
    const std::int64_t originDelta = std::int64_t{stride} * offsetY + offsetX;
    if (!AddSignedOffset(base, originDelta, origin))
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires readable source planes");
    const std::int64_t lastRowDelta = std::int64_t{stride} * (rows - 1);
    std::uintptr_t lastRow = 0;
    if (!AddSignedOffset(origin, lastRowDelta, lastRow))
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires readable source planes");
    const auto rowBytes = static_cast<std::size_t>(width);
    const std::uintptr_t minRow = origin <= lastRow ? origin : lastRow;
    const std::uintptr_t maxRow = origin <= lastRow ? lastRow : origin;
    if (rowBytes - 1 > std::numeric_limits<std::uintptr_t>::max() - maxRow)
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires readable source planes");
    const std::size_t spanBytes = static_cast<std::size_t>(maxRow - minRow) + rowBytes;
    if (CheckReadable(reinterpret_cast<const void*>(minRow), spanBytes))
        return reinterpret_cast<const std::uint8_t*>(origin);
    for (std::int64_t row = 0; row < rows; ++row) {
        std::uintptr_t rowAddress = 0;
        if (!AddSignedOffset(origin, std::int64_t{stride} * row, rowAddress) ||
            !CheckReadable(reinterpret_cast<const void*>(rowAddress), rowBytes))
            throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires readable source planes");
    }
    return reinterpret_cast<const std::uint8_t*>(origin);
}

struct Reference {
    void* object = nullptr;

    ~Reference() noexcept {
        if (!object) return;
        try {
            const void* entry = ResolveSlot(object, ReleaseSlot);
            reinterpret_cast<std::int32_t (APS5_VABI*)(const void*)>(const_cast<void*>(entry))(object);
        } catch (...) {
        }
    }
};

}  // namespace

extern "C" {

void** APS5_VABI _ZN6webrtc16VideoFrameBuffer12CropAndScaleEiiiiii_nid_postfix(
    void** result, WebRtcVideoFrameBuffer* buffer, int offsetX, int offsetY, int cropWidth, int cropHeight, int scaledWidth, int scaledHeight) {
    if (!result) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a result");
    if (!Writable(result, sizeof(*result))) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a writable result");
    if (!buffer) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a buffer with a vtable");
    const void* toI420Entry = ResolveSlot(buffer, ToI420Slot);
    if (scaledWidth <= 0 || scaledHeight <= 0) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a positive scaled size");
    const int chromaStride = scaledWidth / 2 + scaledWidth % 2;
    const std::int64_t chromaRows = (std::int64_t{scaledHeight} + 1) / 2;
    if (std::int64_t{scaledWidth} * scaledHeight + 2 * std::int64_t{chromaStride} * chromaRows > std::numeric_limits<int>::max())
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a scaled size whose planes fit in int");
    const std::int64_t rows = cropHeight < 0 ? -std::int64_t{cropHeight} : std::int64_t{cropHeight};
    if (cropWidth <= 0 || cropWidth > MaximumCropDimension || rows == 0 || rows > MaximumCropDimension)
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a crop size the scaler accepts");
    Reference source;
    reinterpret_cast<ToI420>(const_cast<void*>(toI420Entry))(&source.object, buffer);
    if (!source.object) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a buffer that converts to I420");
    const std::int64_t sourceWidth = Call<std::int32_t>(source.object, WidthSlot);
    const std::int64_t sourceHeight = Call<std::int32_t>(source.object, HeightSlot);
    if (std::int64_t{cropWidth} + offsetX > sourceWidth || rows + offsetY > sourceHeight || offsetX < 0 || offsetY < 0)
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a crop rectangle inside the buffer");
    const int uvOffsetX = offsetX / 2;
    const int uvOffsetY = offsetY / 2;
    offsetX = uvOffsetX * 2;
    offsetY = uvOffsetY * 2;
    const int strideY = Call<std::int32_t>(source.object, StrideYSlot);
    const int strideU = Call<std::int32_t>(source.object, StrideUSlot);
    const int strideV = Call<std::int32_t>(source.object, StrideVSlot);
    const std::uint8_t* dataY = Call<const std::uint8_t*>(source.object, DataYSlot);
    const std::uint8_t* dataU = Call<const std::uint8_t*>(source.object, DataUSlot);
    const std::uint8_t* dataV = Call<const std::uint8_t*>(source.object, DataVSlot);
    if (!dataY || !dataU || !dataV) throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a buffer with three planes");
    const std::int64_t uvWidth = (std::int64_t{cropWidth} + 1) / 2;
    const std::int64_t uvRows = (rows + 1) / 2;
    const std::uint8_t* planeY = ValidatePlane(dataY, strideY, offsetX, offsetY, cropWidth, rows);
    const std::uint8_t* planeU = ValidatePlane(dataU, strideU, uvOffsetX, uvOffsetY, uvWidth, uvRows);
    const std::uint8_t* planeV = ValidatePlane(dataV, strideV, uvOffsetX, uvOffsetY, uvWidth, uvRows);
    WebRtcRefCountedI420Buffer* created = nullptr;
    _ZN6webrtc10I420Buffer6CreateEiiiii_nid_postfix(&created, scaledWidth, scaledHeight, scaledWidth, chromaStride, chromaStride);
    Reference target{created};
    WebRtcI420Buffer& destination = created->buffer;
    if (libyuv::I420Scale(planeY, strideY, planeU, strideU, planeV, strideV, cropWidth, cropHeight,
                          _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&destination), destination.strideY,
                          _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&destination), destination.strideU,
                          _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&destination), destination.strideV,
                          destination.width, destination.height, libyuv::kFilterBox) != 0)
        throw std::runtime_error("VideoFrameBuffer::CropAndScale could not scale the planes");
    void* published = created;
    if (!CopyOut(result, published))
        throw std::invalid_argument("VideoFrameBuffer::CropAndScale requires a writable result");
    target.object = nullptr;
    return result;
}

}
