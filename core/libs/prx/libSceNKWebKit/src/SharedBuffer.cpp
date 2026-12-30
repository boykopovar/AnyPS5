// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/SharedBuffer.cpp
/*
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
 * Copyright (C) Research In Motion Limited 2009-2010. All rights reserved.
 * Copyright (C) 2015 Canon Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/SharedBufferExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <utility>
#include <variant>

namespace NKWebKit::SharedBufferAbi {

NetworkAbi::SharedPointer<SharedBuffer> CreateSharedBuffer(const std::uint8_t* data, std::size_t size) {
    SegmentEntry entry;
    entry.segment.data = new DataSegment;
    entry.segment.data->bytes.Append(data, size);
    NetworkAbi::SharedPointer<SharedBuffer> buffer;
    buffer.data = new SharedBuffer;
    buffer.data->segments.Append(std::move(entry));
    buffer.data->size = size;
    return buffer;
}

}  // namespace NKWebKit::SharedBufferAbi

extern "C" {

const std::uint8_t* APS5_VABI _ZNK7WebCore12SharedBuffer4dataEv(const NKWebKit::SharedBufferAbi::SharedBuffer* self) {
    NKWebKit::RequireWebKitAfter610(__func__);
    const auto& segments = NKWebKit::CheckedGuest(self, __func__).segments;
    if (!segments.Size()) return nullptr;
    using NKWebKit::SharedBufferAbi::SegmentKind;
    const auto& segment = *segments[0].segment.data;
    switch (segment.kind) {
    case SegmentKind::Bytes:
        return segment.bytes.begin();
    case SegmentKind::MappedFile:
        return reinterpret_cast<const NKWebKit::SharedBufferAbi::MappedFile&>(segment.bytes).data;
    case SegmentKind::Provider: {
        auto* const callable = reinterpret_cast<const NKWebKit::SharedBufferAbi::Provider&>(segment.bytes).data;
        return NKWebKit::CheckedGuest(callable, __func__).vtable->call(callable);
    }
    }
    throw std::bad_variant_access();
}

}
