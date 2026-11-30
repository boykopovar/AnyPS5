// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/page/WheelEventDeltaFilter.cpp#L39-L127
/*
 * Copyright (C) 2015-2016 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/WheelEventDeltaFilterFactoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include <array>
#include <cmath>
#include <memory>

namespace {

using NKWebKit::WheelFactoryAbi::FilterUniquePtr;
using NKWebKit::WheelFactoryAbi::Vtable;
using NKWebKit::WheelFactoryAbi::WheelEventDeltaFilter;
using WebCore::FloatSize;

struct BasicWheelEventDeltaFilter {
    WheelEventDeltaFilter filter;
    std::array<FloatSize, 3> recentDeltas;
    std::size_t deltaCount;
    std::size_t nextDelta;
};

struct VtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Vtable dispatch;
};

static_assert(offsetof(BasicWheelEventDeltaFilter, filter) == 0);
static_assert(std::is_standard_layout_v<BasicWheelEventDeltaFilter>);
static_assert(offsetof(VtableStorage, dispatch) == 16);

BasicWheelEventDeltaFilter* Basic(WheelEventDeltaFilter* filter) {
    return reinterpret_cast<BasicWheelEventDeltaFilter*>(filter);
}

void APS5_VABI Destroy(WheelEventDeltaFilter* filter) {
    std::destroy_at(Basic(filter));
}

void APS5_VABI Delete(WheelEventDeltaFilter* filter) {
    Destroy(filter);
    _ZN3WTF8fastFreeEPv(filter);
}

void APS5_VABI UpdateFromDelta(WheelEventDeltaFilter* filter, const FloatSize& delta) {
    filter->filteredDelta = delta;
    if (!filter->filteringDeltas) return;

    auto& basic = *Basic(filter);
    basic.recentDeltas[basic.nextDelta] = delta;
    basic.nextDelta = (basic.nextDelta + 1) % basic.recentDeltas.size();
    if (basic.deltaCount < basic.recentDeltas.size()) ++basic.deltaCount;

    std::size_t vertical = 0;
    for (std::size_t i = 0; i < basic.deltaCount; ++i) {
        const auto& recent = basic.recentDeltas[i];
        vertical += std::abs(recent.m_height) > std::abs(recent.m_width);
    }
    if (vertical == basic.deltaCount) filter->filteredDelta.m_width = 0;
    else if (!vertical) filter->filteredDelta.m_height = 0;
}

void APS5_VABI BeginFilteringDeltas(WheelEventDeltaFilter* filter) {
    auto& basic = *Basic(filter);
    basic.deltaCount = 0;
    basic.nextDelta = 0;
    filter->filteringDeltas = true;
}

void APS5_VABI EndFilteringDeltas(WheelEventDeltaFilter* filter) {
    filter->filteredDelta = {};
    filter->filteringDeltas = false;
}

const VtableStorage BasicVtable{0, nullptr, {&Destroy, &Delete, &UpdateFromDelta, &BeginFilteringDeltas, &EndFilteringDeltas}};

} // namespace

FilterUniquePtr APS5_VABI _ZN7WebCore21WheelEventDeltaFilter6createEv() {
    auto* storage = static_cast<BasicWheelEventDeltaFilter*>(_ZN3WTF10fastMallocEm(sizeof(BasicWheelEventDeltaFilter)));
    auto* filter = std::construct_at(storage);
    filter->filter.vptr = &BasicVtable.dispatch;
    return FilterUniquePtr(&filter->filter);
}
