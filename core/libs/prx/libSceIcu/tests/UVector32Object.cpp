#include "prx/libSceIcu/UVector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t LargestCapacity = std::numeric_limits<std::int32_t>::max() / 4;
constexpr std::size_t ObjectSize = 32;
constexpr std::size_t Count = 8;
constexpr std::size_t Capacity = 12;
constexpr std::size_t MaxCapacity = 16;
constexpr std::size_t Elements = 24;
constexpr std::size_t NoRequest = 1;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using PlainConstructor = void (APS5_VABI*)(void*, std::int32_t*);
using SizedConstructor = void (APS5_VABI*)(void*, std::int32_t, std::int32_t*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "uvector32 object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "uvector32 object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;
std::size_t lastRequest = NoRequest;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    lastRequest = size;
    if (failAllocations) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

struct alignas(8) Memory {
    unsigned char bytes[48];

    Memory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = ObjectSize; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }
};

template <typename T>
T Get(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Put(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

const Slot* VtableOf(const void* object) {
    return Get<const Slot*>(object, 0);
}

const PlainConstructor plain[] = {&_ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix, &_ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix};
const SizedConstructor sized[] = {&_ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix, &_ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix};

void ExpectFields(const void* object, const Slot* vtable, std::int32_t capacity, bool allocated, const char* what) {
    Expect(VtableOf(object) == vtable, what);
    ExpectInt(Get<std::int32_t>(object, Count), 0, what);
    ExpectInt(Get<std::int32_t>(object, Capacity), capacity, what);
    ExpectInt(Get<std::int32_t>(object, MaxCapacity), 0, what);
    Expect((Get<const void*>(object, Elements) != nullptr) == allocated, what);
}

const Slot* Constructors() {
    const Slot* table = nullptr;
    for (int variant = 0; variant < 2; ++variant) {
        Memory object;
        std::int32_t status = Success;
        plain[variant](object.get(), &status);
        ExpectInt(status, Success, "the default constructor keeps the status");
        ExpectInt(liveAllocations, 1, "the default constructor allocates the element array");
        ExpectInt(static_cast<std::int64_t>(lastRequest), DefaultCapacity * 4, "the default capacity is 8 elements");
        if (!table) table = VtableOf(object.get());
        ExpectFields(object.get(), table, DefaultCapacity, true, "the default constructor");
        Expect(object.CanaryIntact(), "the constructor writes only the 32-byte object");
        _ZN6icu_689UVector32D1Ev_nid_postfix(object.get());
        ExpectInt(liveAllocations, 0, "the destructor frees the element array");
        Expect(Get<const void*>(object.get(), Elements) == nullptr, "the destructor clears the element array");
        ExpectInt(Get<std::int32_t>(object.get(), Capacity), DefaultCapacity, "the destructor leaves the capacity alone");
        Expect(VtableOf(object.get()) == table && object.CanaryIntact(), "the destructor leaves the vtable pointer alone");

        Memory five;
        sized[variant](five.get(), 5, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), 5 * 4, "the sized constructor allocates the requested capacity");
        ExpectFields(five.get(), table, 5, true, "the sized constructor");
        Get<std::int32_t*>(five.get(), Elements)[4] = 42;
        Put<std::int32_t>(five.get(), Count, 5);
        _ZN6icu_689UVector32D2Ev_nid_postfix(five.get());
        ExpectInt(Get<std::int32_t>(five.get(), Count), 5, "the destructor leaves the count alone");
        Expect(Get<const void*>(five.get(), Elements) == nullptr, "the base destructor clears the element array");

        Memory one;
        sized[variant](one.get(), 1, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), 4, "a capacity of 1 allocates one element");
        ExpectFields(one.get(), table, 1, true, "a capacity of 1");
        _ZN6icu_689UVector32D1Ev_nid_postfix(one.get());
        ExpectInt(status, Success, "the constructors keep a success status");
        ExpectInt(liveAllocations, 0, "every element array is freed");
    }
    return table;
}

void Capacities(const Slot* table) {
    const std::int32_t replaced[] = {0, -1, std::numeric_limits<std::int32_t>::min()};
    for (const std::int32_t capacity : replaced) {
        Memory object;
        std::int32_t status = Success;
        sized[0](object.get(), capacity, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), DefaultCapacity * 4, "a capacity below 1 becomes the default");
        ExpectFields(object.get(), table, DefaultCapacity, true, "a capacity below 1");
        _ZN6icu_689UVector32D1Ev_nid_postfix(object.get());
    }

    const std::int32_t oversized[] = {LargestCapacity + 1, std::numeric_limits<std::int32_t>::max()};
    for (const std::int32_t capacity : oversized) {
        Memory object;
        std::int32_t status = Success;
        lastRequest = NoRequest;
        sized[1](object.get(), capacity, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), static_cast<std::int64_t>(NoRequest), "an oversized capacity allocates zero bytes");
        ExpectInt(status, Success, "an oversized capacity keeps the status");
        ExpectFields(object.get(), table, 0, true, "an oversized capacity gets the zero-length array and capacity 0");
        ExpectInt(liveAllocations, 0, "the zero-length array is not a heap block");
        _ZN6icu_689UVector32D1Ev_nid_postfix(object.get());
        ExpectInt(liveAllocations, 0, "freeing the zero-length array releases nothing");
        Expect(Get<const void*>(object.get(), Elements) == nullptr, "the destructor clears the zero-length array");
    }

    Memory largest;
    std::int32_t status = Success;
    failAllocations = true;
    sized[0](largest.get(), LargestCapacity, &status);
    failAllocations = false;
    ExpectInt(static_cast<std::int64_t>(lastRequest), static_cast<std::int64_t>(LargestCapacity) * 4, "the largest capacity is kept");
    ExpectInt(status, MemoryAllocationError, "a failed allocation sets U_MEMORY_ALLOCATION_ERROR");
    ExpectFields(largest.get(), table, 0, false, "a failed allocation");
    _ZN6icu_689UVector32D1Ev_nid_postfix(largest.get());

    Memory failed;
    status = IllegalArgument;
    plain[0](failed.get(), &status);
    ExpectInt(status, IllegalArgument, "a failed status is kept");
    ExpectFields(failed.get(), table, DefaultCapacity, true, "a failed status still allocates, as UVector32::_init does not check it");
    _ZN6icu_689UVector32D1Ev_nid_postfix(failed.get());

    Memory unchecked;
    sized[1](unchecked.get(), 3, nullptr);
    ExpectFields(unchecked.get(), table, 3, true, "a successful constructor never reads the status");
    _ZN6icu_689UVector32D1Ev_nid_postfix(unchecked.get());
    ExpectInt(liveAllocations, 0, "the capacity checks free every element array");
}

void Vtable(const Slot* table) {
    Expect(table[-1] == nullptr && reinterpret_cast<std::ptrdiff_t>(table[-2]) == 0, "the vtable has no RTTI record and no offset to top");
    Expect(table[0] != table[1] && table[1] != table[2] && table[0] != table[2], "the three virtual slots are distinct members");
#ifndef _WIN32
    Expect(table[0] == reinterpret_cast<Slot>(&_ZN6icu_689UVector32D1Ev_nid_postfix), "slot 0 is the complete destructor");
    Expect(table[1] == reinterpret_cast<Slot>(&_ZN6icu_689UVector32D0Ev_nid_postfix), "slot 1 is the deleting destructor");
    Expect(table[2] == reinterpret_cast<Slot>(&_ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix), "slot 2 is getDynamicClassID");
#endif

    std::int32_t status = Success;
    void* object = uprv_malloc_nid_postfix(ObjectSize);
    _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(object, 16, &status);
    ExpectInt(liveAllocations, 2, "an object from uprv_malloc with its element array");
    reinterpret_cast<Destructor>(const_cast<void*>(VtableOf(object)[1]))(object);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees the elements and the object");

    object = uprv_malloc_nid_postfix(ObjectSize);
    _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(object, &status);
    reinterpret_cast<Destructor>(const_cast<void*>(VtableOf(object)[0]))(object);
    ExpectInt(liveAllocations, 1, "the complete destructor through slot 0 keeps the object");
    Expect(Get<const void*>(object, Elements) == nullptr, "an object destroyed through slot 0");
    uprv_free_nid_postfix(object);
    ExpectInt(liveAllocations, 0, "the object is freed by its owner");
}

void Faulting(const Slot* table) {
    std::int32_t status = Success;
    Expect(Faults([&] { plain[0](nullptr, &status); }), "a null object faults");
    ExpectInt(liveAllocations, 0, "nothing is allocated for a null object");
    Memory object;
    failAllocations = true;
    Expect(Faults([&] { sized[0](object.get(), 4, nullptr); }), "a failed allocation writes the status");
    failAllocations = false;
    ExpectFields(object.get(), table, 0, false, "the object is written before the allocation");
    Expect(Faults([] { _ZN6icu_689UVector32D1Ev_nid_postfix(nullptr); }), "destroying a null object faults");
    Expect(Faults([] { _ZN6icu_689UVector32D0Ev_nid_postfix(nullptr); }), "deleting a null object faults");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    const Slot* table = Constructors();
    Capacities(table);
    Vtable(table);
    Faulting(table);
    ExpectInt(liveAllocations, 0, "every block from uprv_malloc is released");
    std::puts("guest ICU UVector32 object tests passed");
}
