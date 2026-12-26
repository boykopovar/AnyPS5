#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

using GuestLocale::LibcxxFacet;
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

struct Ios;
using Callback = void (APS5_VABI*)(int, Ios*, int);

struct Ios {
    const void* vtable{};
    std::uint32_t flags{};
    std::int64_t precision{};
    std::int64_t width{};
    std::uint32_t state{};
    std::uint32_t exceptions{};
    void* buffer{};
    LibcxxLocale locale{};
    Callback* callbacks{};
    int* callbackIndexes{};
    std::uint64_t callbackCount{};
    std::uint64_t callbackCapacity{};
    void* integers{};
    std::uint64_t integerCount{};
    std::uint64_t integerCapacity{};
    void* pointers{};
    std::uint64_t pointerCount{};
    std::uint64_t pointerCapacity{};
    void* tie{};
    int fill{};
};

static_assert(offsetof(Ios, locale) == 0x30 && offsetof(Ios, tie) == 0x88 && sizeof(Ios) == 0x98);

int released = 0;

void APS5_VABI FailFacetCall(LibcxxFacet*) { std::abort(); }
void APS5_VABI CountReleased(LibcxxFacet*) { ++released; }

const GuestLocale::LibcxxFacetVtable facetVtable{FailFacetCall, FailFacetCall, CountReleased};

struct CustomLocale {
    LibcxxFacet facet{&facetVtable, -1};
    LibcxxLocale locale{};

    CustomLocale() {
        _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&locale, _ZNSt3__16locale7classicEv_nid_postfix(), &facet, 3);
        Require(facet.sharedOwners == 0);
    }

    void Destroy() { _ZNSt3__16localeD1Ev_nid_postfix(&locale); }
};

const LibcxxLocale& Classic() { return *_ZNSt3__16locale7classicEv_nid_postfix(); }

LibcxxLocale GetLocale(const Ios& ios) {
    LibcxxLocale result{};
    Require(_ZNKSt3__18ios_base6getlocEv_nid_postfix(&result, &ios) == &result);
    return result;
}

LibcxxLocale Imbue(Ios& ios, const LibcxxLocale& locale) {
    LibcxxLocale result{};
    Require(_ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, &ios, &locale) == &result);
    return result;
}

Ios Initialized(void* buffer) {
    Ios ios;
    std::memset(static_cast<void*>(&ios), 0xa5, sizeof(ios));
    _ZNSt3__18ios_base4initEPv_nid_postfix(&ios, buffer);
    return ios;
}

void TestInit() {
    int buffer = 0;
    for (void* const given : {static_cast<void*>(&buffer), static_cast<void*>(nullptr)}) {
        const auto ios = Initialized(given);
        std::uint64_t vtable = 0;
        std::memcpy(&vtable, &ios.vtable, sizeof(vtable));
        Require(vtable == 0xa5a5a5a5a5a5a5a5 && ios.flags == 0x1002 && ios.precision == 6 && ios.width == 0);
        Require(ios.buffer == given && ios.state == (given == nullptr ? 1u : 0u) && ios.exceptions == 0);
        Require(ios.locale.imp == Classic().imp);
        Require(ios.callbacks == nullptr && ios.callbackIndexes == nullptr && ios.callbackCount == 0 && ios.callbackCapacity == 0);
        Require(ios.integers == nullptr && ios.integerCount == 0 && ios.integerCapacity == 0);
        Require(ios.pointers == nullptr && ios.pointerCount == 0 && ios.pointerCapacity == 0);
        std::uint64_t tie = 0;
        std::memcpy(&tie, &ios.tie, sizeof(tie));
        Require(tie == 0xa5a5a5a5a5a5a5a5 && static_cast<std::uint32_t>(ios.fill) == 0xa5a5a5a5);
    }
}

void TestLocale() {
    released = 0;
    CustomLocale custom;
    auto ios = Initialized(nullptr);
    auto previous = Imbue(ios, custom.locale);
    Require(previous.imp == Classic().imp && ios.locale.imp == custom.locale.imp);
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);

    auto copy = GetLocale(ios);
    Require(copy.imp == custom.locale.imp);
    custom.Destroy();
    _ZNSt3__16localeD1Ev_nid_postfix(&copy);
    Require(released == 0);

    auto same = Imbue(ios, ios.locale);
    Require(same.imp == ios.locale.imp);
    _ZNSt3__16localeD1Ev_nid_postfix(&same);
    Require(released == 0);

    auto replaced = Imbue(ios, Classic());
    Require(ios.locale.imp == Classic().imp && released == 0);
    _ZNSt3__16localeD1Ev_nid_postfix(&replaced);
    Require(released == 1);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&ios);
}

std::string events;
LibcxxLocale seen{};
int throwingIndex = -1;

struct Failure {};

template <char Name>
void APS5_VABI Observe(int event, Ios* ios, int index) {
    events += Name + std::to_string(event) + ":" + std::to_string(index) + " ";
    seen = ios->locale;
    if (index == throwingIndex) throw Failure{};
}

template <typename T, std::size_t Count>
T* Allocate(const std::array<T, Count>& values) {
    auto* const data = static_cast<T*>(malloc_nid_postfix(sizeof(values)));
    std::memcpy(data, values.data(), sizeof(values));
    return data;
}

Ios WithCallbacks() {
    auto ios = Initialized(nullptr);
    ios.callbacks = Allocate(std::array<Callback, 2>{Observe<'a'>, Observe<'b'>});
    ios.callbackIndexes = Allocate(std::array<int, 2>{70, 80});
    ios.callbackCount = ios.callbackCapacity = 2;
    ios.integers = Allocate(std::array<std::int64_t, 1>{1});
    ios.pointers = Allocate(std::array<void*, 1>{nullptr});
    return ios;
}

void TestCallbacks() {
    released = 0;
    CustomLocale custom;
    auto ios = WithCallbacks();
    events.clear();
    auto previous = Imbue(ios, custom.locale);
    Require(events == "b1:80 a1:70 " && seen.imp == custom.locale.imp);
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);

    throwingIndex = 80;
    bool thrown = false;
    LibcxxLocale result{};
    events.clear();
    try {
        _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, &ios, &Classic());
    } catch (const Failure&) {
        thrown = true;
    }
    throwingIndex = -1;
    Require(thrown && events == "b1:80 " && ios.locale.imp == Classic().imp && released == 0);
    custom.Destroy();
    Require(released == 1);

    CustomLocale last;
    auto classic = Imbue(ios, last.locale);
    _ZNSt3__16localeD1Ev_nid_postfix(&classic);
    last.Destroy();
    events.clear();
    Require(released == 1);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&ios);
    Require(events == "b0:80 a0:70 " && released == 2);

    Ios untouched;
    events.clear();
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&untouched);
    Require(events.empty());
}

void CheckTransferredState(const Ios& actual, const Ios& before) {
    Require(actual.flags == before.flags && actual.precision == before.precision && actual.width == before.width);
    Require(actual.state == before.state && actual.exceptions == before.exceptions && actual.locale.imp == before.locale.imp);
    Require(actual.callbacks == before.callbacks && actual.callbackIndexes == before.callbackIndexes);
    Require(actual.callbackCount == before.callbackCount && actual.callbackCapacity == before.callbackCapacity);
    Require(actual.integers == before.integers && actual.integerCount == before.integerCount && actual.integerCapacity == before.integerCapacity);
    Require(actual.pointers == before.pointers && actual.pointerCount == before.pointerCount && actual.pointerCapacity == before.pointerCapacity);
}

void TestSwap() {
    released = 0;
    CustomLocale custom;
    int leftToken = 0;
    int rightToken = 0;
    auto left = WithCallbacks();
    auto right = Initialized(&rightToken);
    left.vtable = &leftToken;
    left.buffer = left.tie = &leftToken;
    left.fill = 17;
    left.flags = 0x1008;
    left.precision = 31;
    left.width = -2;
    left.state = 4;
    left.exceptions = 1;
    left.integerCount = left.integerCapacity = 1;
    left.pointerCount = left.pointerCapacity = 1;
    right.vtable = &rightToken;
    right.tie = &rightToken;
    right.fill = 42;
    auto previous = Imbue(left, custom.locale);
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);
    custom.Destroy();
    const auto leftBefore = left;
    const auto rightBefore = right;
    events.clear();

    _ZNSt3__18ios_base4swapERS0__nid_postfix(&left, &right);
    CheckTransferredState(left, rightBefore);
    CheckTransferredState(right, leftBefore);
    Require(left.vtable == &leftToken && left.buffer == &leftToken && left.tie == &leftToken && left.fill == 17);
    Require(right.vtable == &rightToken && right.buffer == &rightToken && right.tie == &rightToken && right.fill == 42);
    _ZNSt3__18ios_base4swapERS0__nid_postfix(&right, &right);
    CheckTransferredState(right, leftBefore);
    Require(events.empty() && released == 0);

    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&left);
    Require(events.empty() && released == 0);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&right);
    Require(events == "b0:80 a0:70 " && released == 1);
}

void TestMove() {
    released = 0;
    CustomLocale custom;
    int sourceToken = 0;
    int destinationToken = 0;
    auto source = WithCallbacks();
    source.vtable = &sourceToken;
    source.buffer = source.tie = &sourceToken;
    source.fill = 16;
    source.flags = 0x1008;
    source.precision = 31;
    source.width = -2;
    source.state = 4;
    source.exceptions = 1;
    source.integerCount = source.integerCapacity = 1;
    source.pointerCount = source.pointerCapacity = 1;
    auto previous = Imbue(source, custom.locale);
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);
    custom.Destroy();
    auto remaining = source;
    const auto transferred = source;
    remaining.callbacks = nullptr;
    remaining.callbackIndexes = nullptr;
    remaining.callbackCount = remaining.callbackCapacity = 0;
    remaining.integers = remaining.pointers = nullptr;
    remaining.integerCount = remaining.integerCapacity = 0;
    remaining.pointerCount = remaining.pointerCapacity = 0;

    Ios destination{};
    destination.vtable = &destinationToken;
    destination.buffer = destination.tie = &destinationToken;
    destination.fill = 23;
    events.clear();
    _ZNSt3__18ios_base4moveERS0__nid_postfix(&destination, &source);
    CheckTransferredState(destination, transferred);
    CheckTransferredState(source, remaining);
    Require(source.vtable == &sourceToken && source.buffer == &sourceToken && source.tie == &sourceToken && source.fill == 16);
    Require(destination.vtable == &destinationToken && destination.buffer == nullptr && destination.tie == &destinationToken && destination.fill == 23);
    Require(events.empty() && released == 0);

    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&destination);
    Require(events == "b0:80 a0:70 " && released == 0);
    events.clear();
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&source);
    Require(events.empty() && released == 1);
}

void TestInvalid() {
    GuardedBuffer guarded;
    auto* const beforeGuard = guarded.At(0x38);
    std::memset(beforeGuard, 0, 0x38);
    RequireInvalid([] { _ZNSt3__18ios_base4initEPv_nid_postfix(nullptr, nullptr); });
    RequireInvalid([&] { _ZNSt3__18ios_base4initEPv_nid_postfix(beforeGuard, nullptr); });
    RequireInvalid([] { _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(nullptr); });

    released = 0;
    CustomLocale custom;
    auto ios = Initialized(nullptr);
    LibcxxLocale result{};
    RequireInvalid([&] { _ZNKSt3__18ios_base6getlocEv_nid_postfix(&result, nullptr); });
    RequireInvalid([&] { _ZNKSt3__18ios_base6getlocEv_nid_postfix(nullptr, &ios); });
    RequireInvalid([&] { _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, &ios, nullptr); });
    RequireInvalid([&] { _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(nullptr, &ios, &custom.locale); });
    const LibcxxLocale empty{};
    RequireInvalid([&] { _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, &ios, &empty); });
    RequireInvalid([&] { _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, beforeGuard, &custom.locale); });
    Require(ios.locale.imp == Classic().imp && released == 0);

    ios.callbackCount = 1;
    RequireInvalid([&] { _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&result, &ios, &custom.locale); });
    ios.callbackCount = 0;
    Require(ios.locale.imp == custom.locale.imp);
    custom.Destroy();
    Require(released == 0);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&ios);
    Require(released == 1);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestInit();
    TestLocale();
    TestCallbacks();
    TestSwap();
    TestMove();
    TestInvalid();
    std::puts("libc++ ios_base tests passed");
    return 0;
}
