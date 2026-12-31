#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxIosBase;
using GuestLocale::LibcxxLocale;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireInvalid(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, location);
}

int released = 0;
std::vector<int> events;

void APS5_VABI FailFacetCall(LibcxxFacet*) { std::abort(); }
void APS5_VABI CountReleased(LibcxxFacet*) { ++released; }
void APS5_VABI Observe(int event, void*, int index) { events.insert(events.end(), {event, index}); }

const GuestLocale::LibcxxFacetVtable facetVtable{FailFacetCall, FailFacetCall, CountReleased};

template <typename T>
T* Allocate(const std::vector<T>& values) {
    auto* const data = static_cast<T*>(malloc_nid_postfix(values.size() * sizeof(T)));
    std::copy(values.begin(), values.end(), data);
    return data;
}

void Swap(void* left, void* right) {
    _ZNSt3__18ios_base4swapERS0__nid_postfix(left, right);
}

void Imbue(LibcxxIosBase& ios, LibcxxFacet& facet) {
    LibcxxLocale custom{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&custom, _ZNSt3__16locale7classicEv_nid_postfix(), &facet, 3);
    LibcxxLocale previous{};
    _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&previous, &ios, &custom);
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);
    _ZNSt3__16localeD1Ev_nid_postfix(&custom);
}

void RequireExchanged(const LibcxxIosBase& now, const LibcxxIosBase& before, const LibcxxIosBase& other) {
    Require(now.vtable == before.vtable && now.buffer == before.buffer);
    Require(now.flags == other.flags && now.precision == other.precision && now.width == other.width);
    Require(now.state == other.state && now.exceptions == other.exceptions && now.locale.imp == other.locale.imp);
    Require(now.callbacks == other.callbacks && now.callbackIndexes == other.callbackIndexes);
    Require(now.callbackCount == other.callbackCount && now.callbackCapacity == other.callbackCapacity);
    Require(now.integers == other.integers && now.integerCount == other.integerCount && now.integerCapacity == other.integerCapacity);
    Require(now.pointers == other.pointers && now.pointerCount == other.pointerCount && now.pointerCapacity == other.pointerCapacity);
}

void TestSwap() {
    int leftBuffer = 0;
    int rightBuffer = 0;
    LibcxxFacet facet{&facetVtable, -1};
    LibcxxIosBase left{};
    LibcxxIosBase right{};
    _ZNSt3__18ios_base4initEPv_nid_postfix(&left, &leftBuffer);
    _ZNSt3__18ios_base4initEPv_nid_postfix(&right, &rightBuffer);
    int leftVtable = 0;
    int rightVtable = 0;
    left.vtable = &leftVtable;
    right.vtable = &rightVtable;
    Imbue(left, facet);
    left.flags = 0x4108;
    left.precision = 12;
    left.width = 34;
    left.state = 0x2;
    left.exceptions = 0x1;
    left.callbacks = Allocate<GuestLocale::LibcxxIosCallback>({Observe, Observe});
    left.callbackIndexes = Allocate<int>({20, 30});
    left.callbackCount = left.callbackCapacity = 2;
    left.integers = Allocate<std::int64_t>({5, 6, 7});
    left.integerCount = 1;
    left.integerCapacity = 3;
    right.pointers = Allocate<void*>({&facet});
    right.pointerCount = right.pointerCapacity = 1;
    right.exceptions = 0x4;
    const auto leftBefore = left;
    const auto rightBefore = right;

    events.clear();
    Swap(&left, &right);
    Require(events.empty() && released == 0);
    RequireExchanged(left, leftBefore, rightBefore);
    RequireExchanged(right, rightBefore, leftBefore);

    const auto swapped = right;
    Swap(&right, &right);
    RequireExchanged(right, swapped, swapped);

    _ZNSt3__18ios_baseD2Ev_nid_postfix(&left);
    Require(events.empty() && released == 0);
    _ZNSt3__18ios_baseD2Ev_nid_postfix(&right);
    Require(events == std::vector<int>({0, 30, 0, 20}) && released == 1);
}

void TestInaccessible() {
    LibcxxIosBase ios{};
    ios.flags = 7;
    const auto before = ios;
    GuardedBuffer guarded;
    auto* const partial = guarded.At<LibcxxIosBase>(1);
    RequireInvalid([&] { Swap(&ios, nullptr); });
    RequireInvalid([&] { Swap(nullptr, &ios); });
    RequireInvalid([&] { Swap(&ios, reinterpret_cast<std::byte*>(partial) + 8); });
    Require(std::memcmp(&ios, &before, sizeof(ios)) == 0);

    LibcxxIosBase stored{};
    stored.flags = 9;
    GuardedBuffer constant;
    auto* const readOnly = constant.At<LibcxxIosBase>(1);
    std::memcpy(readOnly, &stored, sizeof(stored));
    constant.ReadOnly();
    RequireInvalid([&] { Swap(&ios, readOnly); });
    RequireInvalid([&] { Swap(readOnly, &ios); });
    Require(std::memcmp(&ios, &before, sizeof(ios)) == 0);
    Require(std::memcmp(readOnly, &stored, sizeof(stored)) == 0);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestSwap();
    TestInaccessible();
    std::puts("libc++ ios_base swap tests passed");
    return 0;
}
