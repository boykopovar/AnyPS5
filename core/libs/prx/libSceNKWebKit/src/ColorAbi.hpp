// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Color.h
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Color.cpp
/*
 * Copyright (C) 2003-2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <utility>

namespace NKWebKit::ColorAbi {

struct ColorComponents {
    std::uint32_t refCount;
    float values[4];
};

constexpr unsigned ColorFlagsShift = 48;
constexpr unsigned ColorSpaceShift = 56;
constexpr std::uint64_t ValidColorFlag = 1ULL << (ColorFlagsShift + 2);
constexpr std::uint64_t OutOfLineColorFlag = 1ULL << (ColorFlagsShift + 3);
constexpr std::uint64_t SRGBColorSpace = 17;
constexpr std::uint64_t ValidInlineColor = SRGBColorSpace << ColorSpaceShift | ValidColorFlag;

class Color {
public:
    explicit Color(std::uint64_t value = 0) : m_value(value) {}
    Color(const Color& other) : m_value(other.m_value) {
        if (auto* const components = Components()) std::atomic_ref(components->refCount).fetch_add(1);
    }
    Color(Color&& other) noexcept : m_value(std::exchange(other.m_value, 0)) {}
    Color& operator=(const Color&) = delete;
    ~Color() {
        auto* const components = Components();
        if (components && std::atomic_ref(components->refCount).fetch_sub(1) == 1) WtfAbi::FastAllocated::operator delete(components);
    }

    bool operator==(const Color& other) const {
        const auto* const components = Components();
        const auto* const otherComponents = other.Components();
        if (!components || !otherComponents) return m_value == other.m_value;
        const auto isSame = [isMissingEqual = ProgramWebKitVersion() == WebKitVersion::V616](float left, float right) {
            return left == right || (isMissingEqual && std::isnan(left) && std::isnan(right));
        };
        return m_value >> ColorFlagsShift == other.m_value >> ColorFlagsShift
            && std::equal(std::begin(components->values), std::end(components->values), otherComponents->values, isSame);
    }

    void RequireStorage(const char* function) const {
        if (!(m_value & OutOfLineColorFlag)) return;
        if (reinterpret_cast<std::uintptr_t>(Components()) % alignof(ColorComponents)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        RequireWritableGuest(Components(), sizeof(ColorComponents), function);
    }

    std::uint64_t Value() const { return m_value; }
    bool IsValid() const { return m_value & ValidColorFlag; }
    std::uint64_t Space() const { return m_value >> ColorSpaceShift; }
    ColorComponents* Components() const {
        return m_value & OutOfLineColorFlag ? reinterpret_cast<ColorComponents*>(m_value & ((1ULL << ColorFlagsShift) - 1)) : nullptr;
    }

private:
    std::uint64_t m_value;
};

static_assert(sizeof(Color) == 8);

}  // namespace NKWebKit::ColorAbi
