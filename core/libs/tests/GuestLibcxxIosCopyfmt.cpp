#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosCopyfmt.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxLocale;

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TError, typename TAction>
void RequireThrows(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const TError&) {
        thrown = true;
    }
    Require(thrown, location);
}

struct Ios {
    GuestLocale::LibcxxIosBase base;
    void* tie;
    int fill;
};

static_assert(offsetof(Ios, tie) == 0x88 && sizeof(Ios) == 0x98);

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

int released = 0;

void APS5_VABI FailFacetCall(LibcxxFacet*) { std::abort(); }
void APS5_VABI CountReleased(LibcxxFacet*) { ++released; }

const GuestLocale::LibcxxFacetVtable facetVtable{FailFacetCall, FailFacetCall, CountReleased};

std::string events;
const void* notified = nullptr;
int observedFill = 0;

template <char Name>
void APS5_VABI Observe(int event, void* ios, int index) {
    events += Name + std::to_string(event) + ":" + std::to_string(index) + " ";
    notified = ios;
    observedFill = static_cast<const Ios*>(ios)->fill;
}

template <typename T>
T* Allocate(const std::vector<T>& values, std::uint64_t capacity) {
    if (capacity == 0) return nullptr;
    auto* const data = static_cast<T*>(malloc_nid_postfix(capacity * sizeof(T)));
    std::copy(values.begin(), values.end(), data);
    return data;
}

struct Stream {
    Ios ios{};

    Stream(void* buffer, const std::vector<GuestLocale::LibcxxIosCallback>& callbacks, const std::vector<int>& indexes,
           const std::vector<std::int64_t>& integers, const std::vector<void*>& pointers, std::uint64_t spare = 0) {
        _ZNSt3__18ios_base4initEPv_nid_postfix(&ios, buffer);
        auto& base = ios.base;
        base.callbackCount = callbacks.size();
        base.callbackCapacity = callbacks.size() + spare;
        base.callbacks = Allocate(callbacks, base.callbackCapacity);
        base.callbackIndexes = Allocate(indexes, base.callbackCapacity);
        base.integerCount = integers.size();
        base.integerCapacity = integers.size() + spare;
        base.integers = Allocate(integers, base.integerCapacity);
        base.pointerCount = pointers.size();
        base.pointerCapacity = pointers.size() + spare;
        base.pointers = Allocate(pointers, base.pointerCapacity);
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    ~Stream() { _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&ios); }
};

void* Copy(void* target, const void* source) {
    return _ZNSt3__19basic_iosIcNS_11char_traitsIcEEE7copyfmtERKS3__nid_postfix(target, source);
}

void RequireSameFormat(const Ios& target, const Ios& source) {
    const auto& left = target.base;
    const auto& right = source.base;
    Require(left.flags == right.flags && left.precision == right.precision && left.width == right.width && left.locale.imp == right.locale.imp);
    Require(left.callbackCount == right.callbackCount && left.callbackCapacity >= left.callbackCount);
    Require(left.integerCount == right.integerCount && left.integerCapacity >= left.integerCount);
    Require(left.pointerCount == right.pointerCount && left.pointerCapacity >= left.pointerCount);
    Require(std::equal(left.callbacks, left.callbacks + left.callbackCount, right.callbacks));
    Require(std::equal(left.callbackIndexes, left.callbackIndexes + left.callbackCount, right.callbackIndexes));
    const auto* const integers = static_cast<const std::int64_t*>(left.integers);
    Require(std::equal(integers, integers + left.integerCount, static_cast<const std::int64_t*>(right.integers)));
    const auto* const pointers = static_cast<void* const*>(left.pointers);
    Require(std::equal(pointers, pointers + left.pointerCount, static_cast<void* const*>(right.pointers)));
}

void TestCopy() {
    int leftBuffer = 0;
    int rightBuffer = 0;
    int tie = 0;
    std::vector<std::int64_t> many(700);
    for (std::size_t i = 0; i < many.size(); ++i) many[i] = static_cast<std::int64_t>(i) * -3;
    for (const std::uint64_t spare : {0u, 1u, 900u}) {
        released = 0;
        LibcxxFacet facet{&facetVtable, -1};
        Stream target(&leftBuffer, {Observe<'a'>}, {10}, {5}, {}, spare);
        {
            Stream source(&rightBuffer, {Observe<'b'>, Observe<'c'>}, {20, 30}, many, {&tie, nullptr});
            LibcxxLocale custom{};
            _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&custom, _ZNSt3__16locale7classicEv_nid_postfix(), &facet, 3);
            LibcxxLocale previous{};
            _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&previous, &source.ios, &custom);
            _ZNSt3__16localeD1Ev_nid_postfix(&previous);
            _ZNSt3__16localeD1Ev_nid_postfix(&custom);
            source.ios.base.flags = 0x4108;
            source.ios.base.precision = 12;
            source.ios.base.width = 34;
            source.ios.base.state = EofBit;
            source.ios.tie = &tie;
            source.ios.fill = '*';
            target.ios.fill = ' ';
            target.ios.base.state = FailBit;
            int vtable = 0;
            target.ios.base.vtable = &vtable;
            const auto before = target.ios.base;
            const auto sourceBefore = source.ios.base;

            events.clear();
            Require(Copy(&target.ios, &source.ios) == &target.ios);
            Require(events == "a0:10 c2:30 b2:20 " && notified == &target.ios && observedFill == '*');
            RequireSameFormat(target.ios, source.ios);
            Require(target.ios.tie == &tie && target.ios.fill == '*');
            const auto& base = target.ios.base;
            Require(base.vtable == &vtable && base.buffer == &leftBuffer && base.state == FailBit && base.exceptions == 0);
            Require((base.callbacks == before.callbacks) == (before.callbackCapacity >= 2));
            Require(base.callbackCapacity == std::max<std::uint64_t>(before.callbackCapacity, 2));
            Require((base.integers == before.integers) == (before.integerCapacity >= 700));
            Require(base.integerCapacity == std::max<std::uint64_t>(before.integerCapacity, 700));
            Require((base.pointers == before.pointers) == (before.pointerCapacity >= 2));
            Require(std::memcmp(&source.ios.base, &sourceBefore, sizeof(sourceBefore)) == 0);

            events.clear();
            Copy(&target.ios, &target.ios);
            Require(events.empty() && released == 0);
        }
        Require(released == 0);
        const Stream plain(nullptr, {}, {}, {}, {});
        events.clear();
        Copy(&target.ios, &plain.ios);
        Require(events == "c0:30 b0:20 " && released == 1);
        RequireSameFormat(target.ios, plain.ios);
        Require(target.ios.base.callbackCapacity >= 2 && target.ios.base.integerCapacity >= 700);
    }
}

void TestIosBase() {
    int buffer = 0;
    Stream target(&buffer, {Observe<'a'>}, {10}, {}, {});
    Stream source(nullptr, {Observe<'b'>}, {20}, {7, 8}, {});
    source.ios.fill = '*';
    source.ios.base.exceptions = FailBit;
    target.ios.fill = '_';
    events.clear();
    _ZNSt3__18ios_base7copyfmtERKS0__nid_postfix(&target.ios, &source.ios);
    Require(events.empty() && target.ios.fill == '_' && target.ios.base.exceptions == 0);
    RequireSameFormat(target.ios, source.ios);
    _ZNSt3__18ios_base7copyfmtERKS0__nid_postfix(&target.ios, &target.ios);
    RequireSameFormat(target.ios, source.ios);
}

void TestExceptions() {
    int buffer = 0;
    Stream target(&buffer, {}, {}, {}, {});
    Stream source(&buffer, {}, {}, {}, {});
    source.ios.base.exceptions = FailBit;
    Copy(&target.ios, &source.ios);
    Require(target.ios.base.exceptions == FailBit && target.ios.base.state == 0);
    target.ios.base.exceptions = 0;
    target.ios.base.state = FailBit;
    source.ios.base.flags = 0x8;
    RequireThrows<std::runtime_error>([&] { Copy(&target.ios, &source.ios); });
    Require(target.ios.base.exceptions == FailBit && target.ios.base.state == FailBit && target.ios.base.flags == 0x8);

    Stream detached(nullptr, {}, {}, {}, {});
    source.ios.base.exceptions = BadBit;
    RequireThrows<std::runtime_error>([&] { Copy(&detached.ios, &source.ios); });
    Require(detached.ios.base.state == BadBit);
}

void TestInvalid() {
    int buffer = 0;
    Stream target(&buffer, {Observe<'a'>}, {10}, {1}, {});
    Stream source(&buffer, {}, {}, {}, {});
    source.ios.base.flags = 0x8;
    const auto before = target.ios;
    const auto unchanged = [&] { return std::memcmp(&before, &target.ios, sizeof(before)) == 0; };
    events.clear();
    Require(Copy(nullptr, nullptr) == nullptr);
    RequireThrows<std::invalid_argument>([&] { Copy(&target.ios, nullptr); });
    Require(events.empty() && unchanged());
    RequireThrows<std::invalid_argument>([&] { Copy(nullptr, &source.ios); });
    RequireThrows<std::invalid_argument>([] { _ZNSt3__18ios_base7copyfmtERKS0__nid_postfix(nullptr, nullptr); });
    Require(unchanged());
    GuardedBuffer truncated;
    auto* const partial = truncated.At<GuestLocale::LibcxxIosBase>(1);
    std::memcpy(partial, &source.ios.base, sizeof(*partial));
    RequireThrows<std::invalid_argument>([&] { Copy(&target.ios, partial); });
    Require(unchanged());

    GuardedBuffer guarded;
    auto* const integers = guarded.At<std::int64_t>(1);
    *integers = 3;
    source.ios.base.integers = integers;
    source.ios.base.integerCount = 2;
    const auto inUse = BytesInUse();
    RequireThrows<std::invalid_argument>([&] { Copy(&target.ios, &source.ios); });
    Require(unchanged() && BytesInUse() == inUse);
    for (const std::uint64_t count : {UINT64_MAX, UINT64_MAX / 8, UINT64_MAX / 64}) {
        source.ios.base.integerCount = count;
        RequireThrows<std::bad_alloc>([&] { Copy(&target.ios, &source.ios); });
        Require(unchanged() && BytesInUse() == inUse);
    }
    int index = 99;
    GuestLocale::LibcxxIosCallback callback = Observe<'z'>;
    source.ios.base.callbacks = &callback;
    source.ios.base.callbackIndexes = &index;
    source.ios.base.callbackCount = 1;
    RequireThrows<std::bad_alloc>([&] { Copy(&target.ios, &source.ios); });
    Require(unchanged() && BytesInUse() == inUse);
    Require(target.ios.base.callbacks[0] == Observe<'a'> && target.ios.base.callbackIndexes[0] == 10);
    source.ios.base.callbacks = nullptr;
    source.ios.base.callbackIndexes = nullptr;
    source.ios.base.callbackCount = 0;
    source.ios.base.integers = nullptr;
    source.ios.base.integerCount = 0;
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    const auto before = BytesInUse();
    for (const auto test : {TestCopy, TestIosBase, TestExceptions, TestInvalid}) {
        test();
        Require(BytesInUse() == before);
    }
    std::puts("libc++ copyfmt tests passed");
    return 0;
}
