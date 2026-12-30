// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/filters/FilterOperation.h
/*
 * Copyright (C) 2011-2020 Apple Inc. All rights reserved.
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

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/RegionExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/TransformOperationAbi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <utility>

namespace NKWebKit::Filters {

using ColorValue = WebCore::SRGBA<float>;
using Transforms::BlendingContext;
using WebCore::FilterOperationType;

class Filter;

class FilterRef {
public:
    explicit FilterRef(Filter* adopted) : m_filter(adopted) {}
    FilterRef(FilterRef&& other) : m_filter(std::exchange(other.m_filter, nullptr)) {}
    ~FilterRef() noexcept(false);

    Filter* Get() const { return m_filter; }
    Filter* Leak() { return std::exchange(m_filter, nullptr); }

private:
    Filter* m_filter;
};

using Outsets = std::array<int, 4>;

class Filter : public WtfAbi::FastAllocated {
public:
    Filter(const void* slots, FilterOperationType type, std::uint8_t represented = 0) : m_slots(slots), m_type(type), m_represented(represented) {}

    bool IsIdentity() const { return false; }
    Outsets GetOutsets() const { return {}; }
    bool AffectsOpacity() const { return false; }
    bool MovesPixels() const { return false; }

    bool IsSameType(const Filter& other) const { return m_type == other.m_type; }

    FilterRef Self() {
        std::atomic_ref(m_refCount).fetch_add(1);
        return FilterRef(this);
    }
    void Deref() {
        using DeletingDestructor = void APS5_VABI(Filter*);
        if (std::atomic_ref(m_refCount).fetch_sub(1) != 1) return;
        m_refCount = 1;
        reinterpret_cast<DeletingDestructor*>(static_cast<void* const*>(m_slots)[1])(this);
    }

protected:
    std::uint8_t RepresentedInHeader() const { return m_represented; }

private:
    const void* m_slots;
    std::uint32_t m_refCount{1};
    FilterOperationType m_type;
    std::uint8_t m_represented;
    std::uint8_t m_padding[2]{};
};

static_assert(sizeof(Filter) == sizeof(WebCore::FilterOperation));

inline FilterRef::~FilterRef() noexcept(false) {
    if (m_filter) m_filter->Deref();
}

template<typename TObject>
TObject** Return(TObject** result, FilterRef filter, const char* function) {
    StoreGuest(result, reinterpret_cast<TObject*>(filter.Get()), function);
    filter.Leak();
    return result;
}

inline float Resolved(float component) {
    return std::isnan(component) ? 0 : component;
}

inline ColorValue Resolved(const ColorValue& color) {
    return {Resolved(color.red), Resolved(color.green), Resolved(color.blue), Resolved(color.alpha)};
}

inline ColorValue Clamped(const ColorValue& color) {
    const auto clamp = [](float component) { return std::clamp(component, 0.0f, 1.0f); };
    return {clamp(color.red), clamp(color.green), clamp(color.blue), clamp(color.alpha)};
}

}  // namespace NKWebKit::Filters
