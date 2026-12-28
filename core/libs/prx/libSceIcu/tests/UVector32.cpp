#include "prx/libSceIcu/UVector32.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "unicode/utypes.h"
#include "uvectr32.h"
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <limits>
#include <random>
#include <source_location>

namespace {

constexpr std::int32_t Largest = std::numeric_limits<std::int32_t>::max();

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU UVector32 check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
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
    return failAllocations ? nullptr : std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

struct Pair {
    explicit Pair(std::int32_t capacity) : native(capacity, nativeStatus) {
        _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(&guest, capacity, &status);
        Check();
    }

    ~Pair() { _ZN6icu_689UVector32D1Ev_nid_postfix(&guest); }

    void Check(std::source_location location = std::source_location::current()) {
        Require(status == nativeStatus, location);
        status = nativeStatus = U_ZERO_ERROR;
        Require(_ZNK6icu_689UVector324sizeEv_nid_postfix(&guest) == native.size(), location);
        Require((_ZNK6icu_689UVector325emptyEv_nid_postfix(&guest) != 0) == (native.isEmpty() != 0), location);
        Require(_ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&guest) == native.lastElementi(), location);
        Require(guest.count <= guest.capacity, location);
        for (std::int32_t index = 0; index < native.size(); ++index) Require(guest.elements[index] == native.elementAti(index), location);
    }

    Icu::UVector32 guest{};
    UErrorCode nativeStatus = U_ZERO_ERROR;
    std::int32_t status = U_ZERO_ERROR;
    icu::UVector32 native;
};

void Step(std::mt19937& random, Pair& vector, Pair& other) {
    const auto element = static_cast<std::int32_t>(random() % 12) - 4;
    const auto index = static_cast<std::int32_t>(random() % (vector.native.size() + 3)) - 1;
    auto* self = &vector.guest;
    const auto* argument = &other.guest;
    if (random() % 5 == 0) vector.status = vector.nativeStatus = random() % 2 ? U_PARSE_ERROR : U_USING_DEFAULT_WARNING;
    switch (random() % 17) {
    case 0:
    case 1:
    case 2:
        Require(_ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(self, element, &vector.status) == element);
        vector.native.push(element, vector.nativeStatus);
        break;
    case 3:
    case 4:
        _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, element, index, &vector.status);
        vector.native.insertElementAt(element, index, vector.nativeStatus);
        break;
    case 5:
    case 6:
        _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(self, element, &vector.status);
        vector.native.sortedInsert(element, vector.nativeStatus);
        break;
    case 7:
        _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, element, index);
        vector.native.setElementAt(element, index);
        break;
    case 8:
        if (vector.native.isEmpty()) break;
        _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, index);
        vector.native.removeElementAt(index);
        break;
    case 9:
        Require(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(self, argument) == vector.native.removeAll(other.native));
        break;
    case 10:
        Require(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(self, argument) == vector.native.retainAll(other.native));
        break;
    case 11:
        _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(self, argument, &vector.status);
        vector.native.assign(other.native, vector.nativeStatus);
        break;
    case 12: {
        const auto size = static_cast<std::int32_t>(random() % 30) - 1;
        _ZN6icu_689UVector327setSizeEi_nid_postfix(self, size);
        vector.native.setSize(size);
        break;
    }
    case 13: {
        const auto limit = static_cast<std::int32_t>(random() % 40) - 5;
        const auto applied = limit < 5 ? 0 : limit;
        _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, applied);
        vector.native.setMaxCapacity(applied);
        break;
    }
    case 14: {
        const auto minimum = static_cast<std::int32_t>(random() % 50) - 2;
        const auto grown = _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(self, minimum, &vector.status);
        Require(grown == vector.native.ensureCapacity(minimum, vector.nativeStatus) && (!grown || vector.guest.capacity >= minimum));
        break;
    }
    case 15: {
        const auto minimum = static_cast<std::int32_t>(random() % 50) - 2;
        Require(_ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(self, minimum, &vector.status) ==
                vector.native.expandCapacity(minimum, vector.nativeStatus));
        break;
    }
    case 16:
        if (random() % 4) break;
        _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(self);
        vector.native.removeAllElements();
        break;
    }
    vector.Check();
    const bool equal = vector.native == other.native;
    Require(_ZN6icu_689UVector32eqERKS0__nid_postfix(self, argument) == equal);
    Require(_ZN6icu_689UVector32neERKS0__nid_postfix(self, argument) == !equal);
    Require(_ZNK6icu_689UVector326equalsERKS0__nid_postfix(self, argument) == equal);
    Require(_ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(self, argument) == vector.native.containsAll(other.native));
    Require(_ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(self, argument) == vector.native.containsNone(other.native));
    const auto start = static_cast<std::int32_t>(random() % 8);
    Require(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, element, start) == vector.native.indexOf(element, start));
}

void TestAgainstIcu() {
    std::mt19937 random(68);
    for (int round = 0; round < 300; ++round) {
        Pair first(static_cast<std::int32_t>(random() % 12) - 1);
        Pair second(static_cast<std::int32_t>(random() % 12) - 1);
        for (int step = 0; step < 200; ++step) {
            const bool swapped = random() % 2;
            auto& vector = swapped ? second : first;
            Step(random, vector, random() % 10 ? (swapped ? first : second) : vector);
        }
    }
    Require(liveAllocations == 0);
}

void TestCapacity() {
    std::int32_t status = U_ZERO_ERROR;
    Icu::UVector32 vector{};
    const auto expect = [&](std::int32_t count, std::int32_t capacity, std::int32_t maximum, std::int32_t error, std::source_location location = std::source_location::current()) {
        Require(vector.count == count && vector.capacity == capacity && vector.maxCapacity == maximum && status == error, location);
        status = U_ZERO_ERROR;
    };
    _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(&vector, &status);
    expect(0, 8, 0, U_ZERO_ERROR);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 9, &status) == 1);
    expect(0, 16, 0, U_ZERO_ERROR);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 100, &status) == 1);
    expect(0, 100, 0, U_ZERO_ERROR);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(&vector, 120);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 101, &status) == 1);
    expect(0, 120, 120, U_ZERO_ERROR);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 121, &status) == 0);
    expect(0, 120, 120, U_BUFFER_OVERFLOW_ERROR);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, -1, &status) == 0);
    expect(0, 120, 120, U_ILLEGAL_ARGUMENT_ERROR);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(&vector, 50);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(&vector, 20);
    expect(20, 20, 20, U_ZERO_ERROR);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(&vector, 21);
    expect(20, 20, 20, U_ZERO_ERROR);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(&vector, Largest / 4 + 1);
    expect(20, 20, 20, U_ZERO_ERROR);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(&vector, -1);
    expect(20, 20, 0, U_ZERO_ERROR);
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, Largest / 4 + 1, &status) == 0);
    expect(20, 20, 0, U_ILLEGAL_ARGUMENT_ERROR);
    auto* elements = vector.elements;
    failAllocations = true;
    Require(_ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(&vector, 21, &status) == 0 && vector.elements == elements);
    expect(20, 20, 0, U_MEMORY_ALLOCATION_ERROR);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(&vector, 10);
    expect(20, 20, 10, U_ZERO_ERROR);
    Icu::UVector32 failed{};
    _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(&failed, 5, &status);
    Require(status == U_MEMORY_ALLOCATION_ERROR && !failed.elements && failed.capacity == 0);
    failAllocations = false;
    status = U_ZERO_ERROR;
    _ZN6icu_689UVector32D2Ev_nid_postfix(&failed);
    _ZN6icu_689UVector32D1Ev_nid_postfix(&vector);
    Require(!vector.elements && liveAllocations == 0);

    _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(&vector, Largest, &status);
    expect(0, 0, 0, U_ZERO_ERROR);
    _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&vector, 7, &status);
    expect(1, 1, 0, U_ZERO_ERROR);
    _ZN6icu_689UVector32D1Ev_nid_postfix(&vector);

    vector = {nullptr, 0, 0, 3, nullptr};
    _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(&vector, 0, &status);
    expect(0, 3, 3, U_ZERO_ERROR);
    _ZN6icu_689UVector32D1Ev_nid_postfix(&vector);
    Require(liveAllocations == 0);
}

void TestObject() {
    std::int32_t status = U_ZERO_ERROR;
    auto* vector = static_cast<Icu::UVector32*>(uprv_malloc_nid_postfix(sizeof(Icu::UVector32)));
    _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(vector, &status);
    Require(liveAllocations == 2);
    using GetClassId = const void* (APS5_VABI*)(const Icu::UVector32*);
    using Destroy = void (APS5_VABI*)(Icu::UVector32*);
    const auto* id = _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
    Require(id && reinterpret_cast<GetClassId>(vector->vtable[2])(vector) == id);
    Require(vector->vtable[0] == reinterpret_cast<const void*>(&_ZN6icu_689UVector32D1Ev_nid_postfix));
    reinterpret_cast<Destroy>(vector->vtable[1])(vector);
    Require(liveAllocations == 0);

    Icu::UVector32 failing{};
    _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(&failing, 1, &status);
    _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&failing, 1, &status);
    Require(Throws([&] { _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(&failing, 2, nullptr); }) && failing.count == 1);
    Require(Throws([&] { _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&failing, nullptr, &status); }) && failing.count == 1);
    Require(Throws([] { _ZNK6icu_689UVector324sizeEv_nid_postfix(nullptr); }));
    _ZN6icu_689UVector32D1Ev_nid_postfix(&failing);
    Icu::UVector32 unreadable{nullptr, 1, 1, 0, reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10})};
    Require(Throws([&] { _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&unreadable); }));
    Require(liveAllocations == 0);
}

}

int main() {
    std::int32_t status = U_ZERO_ERROR;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == U_ZERO_ERROR);
    TestCapacity();
    TestObject();
    TestAgainstIcu();
    return 0;
}
