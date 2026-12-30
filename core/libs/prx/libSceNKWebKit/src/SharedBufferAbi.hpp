// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/SharedBuffer.h
/*
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
 * Copyright (C) Research In Motion Limited 2009-2010. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */
#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfGrowableVector.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace NKWebKit::SharedBufferAbi {

enum class SegmentKind : std::uint32_t { Bytes, MappedFile, Provider };

struct DataSegment : WtfAbi::FastAllocated {
    std::atomic<std::uint32_t> refCount{1};
    WtfAbi::GrowableVector<std::uint8_t> bytes;
    SegmentKind kind{SegmentKind::Bytes};
};

struct MappedFile {
    const std::uint8_t* data;
    std::uint32_t size;
};

struct ProviderCallable;

struct ProviderCallableVtable {
    const void* destructors[2];
    const std::uint8_t* (APS5_VABI* call)(ProviderCallable* self);
};

struct ProviderCallable {
    const ProviderCallableVtable* vtable;
};

struct Provider {
    ProviderCallable* data;
    ProviderCallable* size;
};

struct SegmentEntry {
    std::size_t beginPosition{0};
    NetworkAbi::SharedPointer<DataSegment> segment;
};

struct SharedBuffer : WtfAbi::FastAllocated {
    std::atomic<std::uint32_t> refCount{1};
    WtfAbi::GrowableVector<SegmentEntry, 1> segments;
    std::uint8_t isContiguous{1};
    std::size_t size{0};
};

static_assert(sizeof(MappedFile) == sizeof(DataSegment::bytes));
static_assert(sizeof(Provider) == sizeof(DataSegment::bytes));
static_assert(sizeof(DataSegment) == 32);
static_assert(offsetof(DataSegment, bytes) == 8);
static_assert(offsetof(DataSegment, kind) == 24);
static_assert(sizeof(SegmentEntry) == 16);
static_assert(offsetof(SegmentEntry, segment) == 8);
static_assert(sizeof(SharedBuffer) == 56);
static_assert(offsetof(SharedBuffer, segments) == 8);
static_assert(offsetof(SharedBuffer, isContiguous) == 40);
static_assert(offsetof(SharedBuffer, size) == 48);

NetworkAbi::SharedPointer<SharedBuffer> CreateSharedBuffer(const std::uint8_t* data, std::size_t size);

}  // namespace NKWebKit::SharedBufferAbi
