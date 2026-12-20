// Derived from WebKit-300/Source/WebCore/platform/graphics/transforms/TransformOperation.cpp in https://www.playstation.com/content/dam/global_pdc/en-us/external-resources/oss/PS5/webkit/WebKit-300.zip
/*
 * Copyright (C) 2016 Apple Inc.  All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/LegacyTransformOperationExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::TransformOperationGuest {

using WtfAbi::TextStream;

inline constexpr unsigned NumberRespectingIntegers = 1u << 1;

template<typename T>
T ReadGuestValue(const T* pointer, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, pointer, sizeof(T)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

inline void RequireWritableGuestBytes(void* pointer, std::size_t size, const char* function) {
    if (!size) return;
    bool ok = false;
    {
        const GuestArena::HostWrite guard(pointer, size);
        ok = guard.Open() && GuestWritable_nid_no_patch(pointer, size);
    }
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template<typename T>
void RequireWritableGuestValue(T* pointer, const char* function) {
    RequireWritableGuestBytes(pointer, sizeof(T), function);
}

template<typename T>
bool TryPublishGuestValue(T* pointer, const T& value, const T& previous) {
    if (GuestCopyOut_nid_no_patch(pointer, &value, sizeof(T))) return true;
    static_cast<void>(GuestCopyOut_nid_no_patch(pointer, &previous, sizeof(T)));
    return false;
}

struct FastMallocGuard {
    void* ptr = nullptr;

    ~FastMallocGuard() {
        if (ptr) {
            try {
                _ZN3WTF8fastFreeEPv(ptr);
            } catch (...) {
            }
        }
    }
};

inline TextStream& Text(TextStream& stream, const char* text) {
    return _ZN3WTF10TextStreamlsEPKc(&stream, text);
}

inline TextStream& RespectingIntegers(TextStream& stream, double value, const char* function) {
    auto* const flagsPtr = reinterpret_cast<unsigned*>(
        reinterpret_cast<unsigned char*>(&stream) + offsetof(TextStream, formattingFlags));
    const unsigned previousFlags = ReadGuestValue(flagsPtr, function);
    RequireWritableGuestValue(flagsPtr, function);
    const unsigned updatedFlags = previousFlags | NumberRespectingIntegers;
    if (!TryPublishGuestValue(flagsPtr, updatedFlags, previousFlags))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    struct Restore {
        unsigned* target;
        unsigned flags;
        ~Restore() {
            try {
                static_cast<void>(GuestCopyOut_nid_no_patch(target, &flags, sizeof(flags)));
            } catch (...) {
            }
        }
    } restore{flagsPtr, previousFlags};
    return _ZN3WTF10TextStreamlsEd(&stream, value);
}

inline void IncrementLegacyRefCount(const WebCore::LegacyTransformOperation* self, const char* function) {
    auto* const refCountPtr = reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<std::uintptr_t>(self) + offsetof(WebCore::LegacyTransformOperation, m_refCount));
    const std::uint32_t previous = ReadGuestValue(refCountPtr, function);
    RequireWritableGuestValue(refCountPtr, function);
    if (!TryPublishGuestValue(refCountPtr, previous + 1, previous))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template<typename T>
T** StoreLegacyRef(T** result, T* object, const char* function) {
    if (!GuestCopyOut_nid_no_patch(result, &object, sizeof(object)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return result;
}

inline WebCore::LegacyTransformOperation** RefLegacySelf(WebCore::LegacyTransformOperation** result, WebCore::LegacyTransformOperation* self, const char* function) {
    RequireWritableGuestValue(result, function);
    IncrementLegacyRefCount(self, function);
    return StoreLegacyRef(result, self, function);
}

inline void DumpOperationType(TextStream& stream, WebCore::LegacyTransformOperationType type) {
    using Type = WebCore::LegacyTransformOperationType;
    const char* name = nullptr;
    switch (type) {
    case Type::ScaleX: name = "scaleX"; break;
    case Type::ScaleY: name = "scaleY"; break;
    case Type::Scale: name = "scale"; break;
    case Type::TranslateX: name = "translateX"; break;
    case Type::TranslateY: name = "translateY"; break;
    case Type::Translate: name = "translate"; break;
    case Type::Rotate: name = "rotate"; break;
    case Type::SkewX: name = "skewX"; break;
    case Type::SkewY: name = "skewY"; break;
    case Type::Skew: name = "skew"; break;
    case Type::Matrix: name = "matrix"; break;
    case Type::ScaleZ: name = "scaleX"; break;
    case Type::Scale3D: name = "scale3d"; break;
    case Type::TranslateZ: name = "translateZ"; break;
    case Type::Translate3D: name = "translate3d"; break;
    case Type::RotateX: name = "rotateX"; break;
    case Type::RotateY: name = "rotateY"; break;
    case Type::Rotate3D: name = "rotate3d"; break;
    case Type::Matrix3D: name = "matrix3d"; break;
    case Type::Perspective: name = "perspective"; break;
    case Type::Identity: name = "identity"; break;
    case Type::None: name = "none"; break;
    }
    if (name) Text(stream, name);
}

}  // namespace NKWebKit::TransformOperationGuest
