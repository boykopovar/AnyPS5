#include "prx/libSceIcu/ParsePosition.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <limits>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition && errno == EDOM) return;
    std::fprintf(stderr, "ICU ParsePosition check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        errno = EDOM;
        return true;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

void CheckObject(const Icu::ParsePosition& position, std::int32_t index, std::int32_t errorIndex, std::source_location location = std::source_location::current()) {
    using GetClassId = const void* (APS5_VABI*)(const Icu::ParsePosition*);
    Require(position.index == index && position.errorIndex == errorIndex, location);
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(&position) == index, location);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(&position) == errorIndex, location);
    Require(position.vtable[0] == reinterpret_cast<const void*>(&_ZN6icu_6813ParsePositionD1Ev_nid_postfix), location);
    Require(position.vtable[1] == reinterpret_cast<const void*>(&_ZN6icu_6813ParsePositionD0Ev_nid_postfix), location);
    Require(reinterpret_cast<GetClassId>(position.vtable[2])(&position) == _ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix(), location);
}

void TestMembers() {
    Icu::ParsePosition position{nullptr, 5, 6};
    _ZN6icu_6813ParsePositionC1Ev_nid_postfix(&position);
    CheckObject(position, 0, -1);
    position = {nullptr, 5, 6};
    _ZN6icu_6813ParsePositionC2Ev_nid_postfix(&position);
    CheckObject(position, 0, -1);
    for (const std::int32_t index : {std::numeric_limits<std::int32_t>::min(), -1, 0, 7, std::numeric_limits<std::int32_t>::max()}) {
        _ZN6icu_6813ParsePositionC2Ei_nid_postfix(&position, index);
        CheckObject(position, index, -1);
        position.errorIndex = 9;
        Icu::ParsePosition copy{};
        _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(&copy, &position);
        CheckObject(copy, index, 9);
        Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&position, &copy) == 1);
        copy.errorIndex = 8;
        Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&position, &copy) == 0);
        copy = {position.vtable, index ^ 1, 9};
        Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&position, &copy) == 0);
        const void* const other[3] = {};
        copy = {other, 1, 2};
        Require(_ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&copy, &position) == &copy);
        Require(copy.vtable == other && copy.index == index && copy.errorIndex == 9);
    }
    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(&position);
    _ZN6icu_6813ParsePositionD2Ev_nid_postfix(&position);
    Require(position.errorIndex == 9);
}

void TestClone() {
    using Destroy = void (APS5_VABI*)(Icu::ParsePosition*);
    const Icu::ParsePosition position{nullptr, 3, 4};
    auto* copy = _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&position);
    Require(copy && liveAllocations == 1);
    CheckObject(*copy, 3, 4);
    reinterpret_cast<Destroy>(copy->vtable[1])(copy);
    Require(liveAllocations == 0);
    failAllocations = true;
    Require(!_ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&position));
    failAllocations = false;
}

void TestUnreadable() {
    Icu::ParsePosition position{nullptr, 3, 4};
    Require(Throws([] { _ZN6icu_6813ParsePositionC1Ev_nid_postfix(nullptr); }));
    Require(Throws([&] { _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(&position, nullptr); }));
    Require(Throws([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&position, nullptr); }));
    Require(Throws([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(nullptr, &position); }));
    Require(Throws([&] { _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&position, nullptr); }));
    Require(Throws([] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(nullptr); }));
    Require(Throws([] { _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(nullptr); }));
    Require(Throws([] { _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(nullptr); }));
    Require(!position.vtable && position.index == 3 && position.errorIndex == 4 && liveAllocations == 0);
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    errno = EDOM;
    Require(status == 0);
    TestMembers();
    TestClone();
    TestUnreadable();
    return 0;
}
