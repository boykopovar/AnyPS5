#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include <cstdio>
#include <cstdlib>

namespace {

using NKWebKit::WheelFactoryAbi::WheelEventDeltaFilter;

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "WheelEventDeltaFilter check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(condition) Check((condition), __LINE__)

bool DeltaEquals(const WheelEventDeltaFilter& filter, float width, float height) {
    return filter.filteredDelta.m_width == width && filter.filteredDelta.m_height == height;
}

}

int main() {
    auto first = _ZN7WebCore21WheelEventDeltaFilter6createEv();
    auto second = _ZN7WebCore21WheelEventDeltaFilter6createEv();
    Require(first.pointer != second.pointer);
    auto& filter = *first.pointer;
    Require(!filter.filteringDeltas && DeltaEquals(filter, 0, 0));
    filter.vptr->updateFromDelta(&filter, {4, 15});
    Require(DeltaEquals(filter, 4, 15));

    filter.vptr->beginFilteringDeltas(&filter);
    Require(filter.filteringDeltas);
    Require(!second.pointer->filteringDeltas && DeltaEquals(*second.pointer, 0, 0));
    filter.vptr->updateFromDelta(&filter, {-4, 15});
    Require(DeltaEquals(filter, 0, 15));
    filter.vptr->updateFromDelta(&filter, {8, -2});
    Require(DeltaEquals(filter, 8, -2));
    filter.vptr->updateFromDelta(&filter, {3, -3});
    Require(DeltaEquals(filter, 3, -3));
    filter.vptr->updateFromDelta(&filter, {7, -1});
    Require(DeltaEquals(filter, 7, 0));

    filter.vptr->beginFilteringDeltas(&filter);
    filter.vptr->updateFromDelta(&filter, {2, -6});
    Require(DeltaEquals(filter, 0, -6));
    Require(filter.filteredVelocity.m_width == 0 && filter.filteredVelocity.m_height == 0);
    filter.vptr->endFilteringDeltas(&filter);
    Require(!filter.filteringDeltas && DeltaEquals(filter, 0, 0));
    filter.vptr->updateFromDelta(&filter, {-5, -6});
    Require(DeltaEquals(filter, -5, -6));
    return EXIT_SUCCESS;
}
