#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include <cstddef>
#include <type_traits>
#include <utility>

namespace NKWebKit::WheelFactoryAbi {

struct WheelEventDeltaFilter;

struct Vtable {
    void (APS5_VABI *completeDestructor)(WheelEventDeltaFilter*);
    void (APS5_VABI *deletingDestructor)(WheelEventDeltaFilter*);
    void (APS5_VABI *updateFromDelta)(WheelEventDeltaFilter*, const WebCore::FloatSize&);
    void (APS5_VABI *beginFilteringDeltas)(WheelEventDeltaFilter*);
    void (APS5_VABI *endFilteringDeltas)(WheelEventDeltaFilter*);
};

struct WheelEventDeltaFilter {
    const Vtable* vptr;
    WebCore::FloatSize filteredDelta;
    WebCore::FloatSize filteredVelocity;
    bool filteringDeltas;
};

struct FilterUniquePtr {
    WheelEventDeltaFilter* pointer;

    explicit FilterUniquePtr(WheelEventDeltaFilter* value) : pointer(value) {}
    FilterUniquePtr(FilterUniquePtr&& other) noexcept : pointer(std::exchange(other.pointer, nullptr)) {}
    FilterUniquePtr(const FilterUniquePtr&) = delete;
    FilterUniquePtr& operator=(const FilterUniquePtr&) = delete;
    ~FilterUniquePtr() {
        if (pointer) pointer->vptr->deletingDestructor(pointer);
    }
};

static_assert(sizeof(WheelEventDeltaFilter) == 32);
static_assert(offsetof(WheelEventDeltaFilter, filteredDelta) == 8);
static_assert(offsetof(WheelEventDeltaFilter, filteredVelocity) == 16);
static_assert(offsetof(WheelEventDeltaFilter, filteringDeltas) == 24);
static_assert(sizeof(FilterUniquePtr) == 8);
static_assert(!std::is_trivially_destructible_v<FilterUniquePtr>);

} // namespace NKWebKit::WheelFactoryAbi

extern "C" NKWebKit::WheelFactoryAbi::FilterUniquePtr APS5_VABI _ZN7WebCore21WheelEventDeltaFilter6createEv();
