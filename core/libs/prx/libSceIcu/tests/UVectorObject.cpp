#include "prx/libSceIcu/UVectorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t UsingDefaultWarning = -127;
constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t LargestCapacity = std::numeric_limits<std::int32_t>::max() / 8;
constexpr std::size_t ObjectSize = 40;
constexpr std::size_t Count = 8;
constexpr std::size_t Capacity = 12;
constexpr std::size_t Elements = 16;
constexpr std::size_t Deleter = 24;
constexpr std::size_t Comparer = 32;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using PlainConstructor = void (APS5_VABI*)(void*, std::int32_t*);
using SizedConstructor = void (APS5_VABI*)(void*, std::int32_t, std::int32_t*);
using FunctionsConstructor = void (APS5_VABI*)(void*, GuestUObjectDeleter, UKeyComparator, std::int32_t*);
using SizedFunctionsConstructor = void (APS5_VABI*)(void*, GuestUObjectDeleter, UKeyComparator, std::int32_t, std::int32_t*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "uvector object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "uvector object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual), static_cast<long long>(expected));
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
std::size_t lastRequest = 0;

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

std::vector<void*> deleted;

void APS5_VABI RecordDelete(void* pointer) {
    deleted.push_back(pointer);
}

std::int8_t APS5_VABI SameInteger(Icu::Element first, Icu::Element second) {
    return first.integer == second.integer;
}

struct alignas(8) Memory {
    unsigned char bytes[64];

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

struct Kind {
    const char* name;
    PlainConstructor plain[2];
    SizedConstructor sized[2];
    FunctionsConstructor functions[2];
    SizedFunctionsConstructor sizedFunctions[2];
    Destructor deleting;
    Destructor complete;
    Destructor base;
    Slot classId;
};

const Kind vectorKind{"UVector",
                      {&_ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix},
                      {&_ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix},
                      {&_ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix,
                       &_ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix},
                      {&_ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix,
                       &_ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix},
                      &_ZN6icu_687UVectorD0Ev_nid_postfix,
                      &_ZN6icu_687UVectorD1Ev_nid_postfix,
                      &_ZN6icu_687UVectorD2Ev_nid_postfix,
                      reinterpret_cast<Slot>(&_ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix)};

const Kind stackKind{"UStack",
                     {&_ZN6icu_686UStackC1ER10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2ER10UErrorCode_nid_postfix},
                     {&_ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix},
                     {&_ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix,
                      &_ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix},
                     {&_ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix,
                      &_ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix},
                     &_ZN6icu_686UStackD0Ev_nid_postfix,
                     &_ZN6icu_686UStackD1Ev_nid_postfix,
                     &_ZN6icu_686UStackD2Ev_nid_postfix,
                     reinterpret_cast<Slot>(&_ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix)};

void ExpectFields(const void* object, const Slot* vtable, std::int32_t capacity, bool allocated, GuestUObjectDeleter deleter, UKeyComparator comparer,
                  const char* what) {
    Expect(VtableOf(object) == vtable, what);
    ExpectInt(Get<std::int32_t>(object, Count), 0, what);
    ExpectInt(Get<std::int32_t>(object, Capacity), capacity, what);
    Expect((Get<const void*>(object, Elements) != nullptr) == allocated, what);
    Expect(Get<GuestUObjectDeleter>(object, Deleter) == deleter, what);
    Expect(Get<UKeyComparator>(object, Comparer) == comparer, what);
}

void ExpectDestroyed(const void* object, const char* what) {
    ExpectInt(Get<std::int32_t>(object, Count), 0, what);
    Expect(Get<const void*>(object, Elements) == nullptr, what);
}

const Slot* Constructors(const Kind& kind) {
    const Slot* table = nullptr;
    for (int variant = 0; variant < 2; ++variant) {
        Memory plain;
        std::int32_t status = Success;
        kind.plain[variant](plain.get(), &status);
        ExpectInt(status, Success, "the default constructor keeps the status");
        ExpectInt(liveAllocations, 1, "the default constructor allocates the element array");
        ExpectInt(static_cast<std::int64_t>(lastRequest), DefaultCapacity * 8, "the default capacity is 8 elements");
        if (!table) table = VtableOf(plain.get());
        ExpectFields(plain.get(), table, DefaultCapacity, true, nullptr, nullptr, "the default constructor");
        Expect(plain.CanaryIntact(), "the constructor writes only the 40-byte object");
        kind.complete(plain.get());
        ExpectInt(liveAllocations, 0, "the destructor frees the element array");
        ExpectDestroyed(plain.get(), "a destroyed default vector");
        Expect(VtableOf(plain.get()) == table && plain.CanaryIntact(), "the destructor leaves the vtable pointer alone");

        Memory sized;
        kind.sized[variant](sized.get(), 3, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), 3 * 8, "the sized constructor allocates the requested capacity");
        ExpectFields(sized.get(), table, 3, true, nullptr, nullptr, "the sized constructor");
        kind.base(sized.get());
        ExpectDestroyed(sized.get(), "a destroyed sized vector");

        Memory functions;
        kind.functions[variant](functions.get(), &RecordDelete, &SameInteger, &status);
        ExpectFields(functions.get(), table, DefaultCapacity, true, &RecordDelete, &SameInteger, "the constructor with functions");
        kind.complete(functions.get());

        Memory sizedFunctions;
        kind.sizedFunctions[variant](sizedFunctions.get(), &RecordDelete, nullptr, 1, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), 8, "a capacity of 1 allocates one element");
        ExpectFields(sizedFunctions.get(), table, 1, true, &RecordDelete, nullptr, "the sized constructor with functions");
        kind.complete(sizedFunctions.get());
        ExpectInt(status, Success, "the constructors keep a success status");
        ExpectInt(liveAllocations, 0, "every element array is freed");
    }
    Expect(deleted.empty(), "empty vectors call no deleter");
    return table;
}

void Capacities(const Kind& kind, const Slot* table) {
    const std::int32_t replaced[] = {0, -1, std::numeric_limits<std::int32_t>::min(), LargestCapacity + 1, std::numeric_limits<std::int32_t>::max()};
    for (const std::int32_t capacity : replaced) {
        Memory object;
        std::int32_t status = Success;
        kind.sized[0](object.get(), capacity, &status);
        ExpectInt(static_cast<std::int64_t>(lastRequest), DefaultCapacity * 8, "a bogus capacity becomes the default");
        ExpectFields(object.get(), table, DefaultCapacity, true, nullptr, nullptr, "a bogus capacity");
        kind.complete(object.get());
    }

    Memory largest;
    std::int32_t status = Success;
    failAllocations = true;
    kind.sizedFunctions[1](largest.get(), &RecordDelete, &SameInteger, LargestCapacity, &status);
    failAllocations = false;
    ExpectInt(static_cast<std::int64_t>(lastRequest), static_cast<std::int64_t>(LargestCapacity) * 8, "the largest capacity is kept");
    ExpectInt(status, MemoryAllocationError, "a failed allocation sets U_MEMORY_ALLOCATION_ERROR");
    ExpectFields(largest.get(), table, 0, false, &RecordDelete, &SameInteger, "a failed allocation");
    kind.complete(largest.get());
    ExpectDestroyed(largest.get(), "a vector without elements");

    Memory failed;
    status = IllegalArgument;
    lastRequest = 0;
    kind.functions[0](failed.get(), &RecordDelete, &SameInteger, &status);
    ExpectInt(static_cast<std::int64_t>(lastRequest), 0, "a failed status allocates nothing");
    ExpectInt(status, IllegalArgument, "a failed status is kept");
    ExpectFields(failed.get(), table, 0, false, &RecordDelete, &SameInteger, "a vector built with a failed status");
    Expect(failed.CanaryIntact(), "a failed status still writes only the object");
    kind.base(failed.get());

    Memory warned;
    status = UsingDefaultWarning;
    kind.plain[1](warned.get(), &status);
    ExpectInt(status, UsingDefaultWarning, "a warning is kept");
    ExpectFields(warned.get(), table, DefaultCapacity, true, nullptr, nullptr, "a vector built with a warning");
    kind.base(warned.get());
    ExpectInt(liveAllocations, 0, "the capacity checks free every element array");
}

void Deleters(const Kind& kind) {
    int first = 0;
    int second = 0;
    Memory object;
    std::int32_t status = Success;
    kind.sizedFunctions[0](object.get(), &RecordDelete, &SameInteger, 4, &status);
    auto* elements = Get<Icu::Element*>(object.get(), Elements);
    elements[0].pointer = &first;
    elements[1].pointer = nullptr;
    elements[2].pointer = &second;
    elements[3].pointer = &first;
    Put<std::int32_t>(object.get(), Count, 3);
    kind.complete(object.get());
    Expect(deleted.size() == 2 && deleted[0] == &first && deleted[1] == &second, "the destructor deletes the non-null elements below count in order");
    ExpectDestroyed(object.get(), "a destroyed vector with elements");
    ExpectInt(liveAllocations, 0, "the element array is freed after the deleter runs");
    deleted.clear();

    Memory plain;
    kind.plain[0](plain.get(), &status);
    Get<Icu::Element*>(plain.get(), Elements)[0].pointer = &first;
    Put<std::int32_t>(plain.get(), Count, 1);
    kind.base(plain.get());
    Expect(deleted.empty(), "a vector without a deleter deletes nothing");
    ExpectDestroyed(plain.get(), "a destroyed vector without a deleter");

    Memory integers;
    kind.functions[1](integers.get(), &RecordDelete, nullptr, &status);
    auto* values = Get<Icu::Element*>(integers.get(), Elements);
    values[0].pointer = nullptr;
    values[0].integer = 0;
    values[1].pointer = nullptr;
    values[1].integer = 7;
    Put<std::int32_t>(integers.get(), Count, 2);
    kind.complete(integers.get());
    Expect(deleted.size() == 1, "the deleter sees integer elements as pointers like ICU 68.2");
    deleted.clear();
    ExpectInt(liveAllocations, 0, "the deleter checks free every element array");
}

void Vtables(const Kind& kind, const Slot* table) {
    Expect(table[-1] == nullptr && reinterpret_cast<std::ptrdiff_t>(table[-2]) == 0, "the vtable has no RTTI record and no offset to top");
    Expect(table[0] != table[1] && table[1] != table[2] && table[0] != table[2], "the three virtual slots are distinct members");
#ifndef _WIN32
    Expect(table[0] == reinterpret_cast<Slot>(kind.complete), "slot 0 is the complete destructor");
    Expect(table[1] == reinterpret_cast<Slot>(kind.deleting), "slot 1 is the deleting destructor");
    Expect(table[2] == kind.classId, "slot 2 is getDynamicClassID");
#endif

    std::int32_t status = Success;
    void* object = uprv_malloc_nid_postfix(ObjectSize);
    kind.functions[0](object, &RecordDelete, nullptr, &status);
    ExpectInt(liveAllocations, 2, "an object from uprv_malloc with its element array");
    reinterpret_cast<Destructor>(const_cast<void*>(VtableOf(object)[1]))(object);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees the elements and the object");

    object = uprv_malloc_nid_postfix(ObjectSize);
    kind.plain[0](object, &status);
    reinterpret_cast<Destructor>(const_cast<void*>(VtableOf(object)[0]))(object);
    ExpectInt(liveAllocations, 1, "the complete destructor through slot 0 keeps the object");
    ExpectDestroyed(object, "an object destroyed through slot 0");
    uprv_free_nid_postfix(object);
    ExpectInt(liveAllocations, 0, "the object is freed by its owner");
}

void Faulting(const Kind& kind, const Slot* table) {
    std::int32_t status = Success;
    Expect(Faults([&] { kind.plain[0](nullptr, &status); }), "a null object faults");
    Memory object;
    auto* unreadable = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    Expect(Faults([&] { kind.sized[1](object.get(), 4, unreadable); }), "an unreadable status faults");
    ExpectFields(object.get(), table, 0, false, nullptr, nullptr, "the object is written before the status is read");
    ExpectInt(liveAllocations, 0, "nothing is allocated before the status is read");
    Expect(Faults([&] { kind.complete(nullptr); }), "destroying a null object faults");
    Expect(Faults([&] { kind.deleting(nullptr); }), "deleting a null object faults");

    Memory broken;
    kind.functions[0](broken.get(), &RecordDelete, nullptr, &status);
    void* array = Get<void*>(broken.get(), Elements);
    Put<void*>(broken.get(), Elements, nullptr);
    Put<std::int32_t>(broken.get(), Count, 2);
    Expect(Faults([&] { kind.base(broken.get()); }), "a destructor that reads a missing element array faults");
    Expect(deleted.empty(), "no deleter runs before the fault");
    uprv_free_nid_postfix(array);
}

void Run(const Kind& kind) {
    const Slot* table = Constructors(kind);
    Capacities(kind, table);
    Deleters(kind);
    Vtables(kind, table);
    Faulting(kind, table);
    ExpectInt(liveAllocations, 0, kind.name);
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Run(vectorKind);
    Run(stackKind);
    Memory vector;
    Memory stack;
    _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix(vector.get(), &status);
    _ZN6icu_686UStackC1ER10UErrorCode_nid_postfix(stack.get(), &status);
    Expect(VtableOf(vector.get()) != VtableOf(stack.get()), "UVector and UStack have their own vtables");
    _ZN6icu_687UVectorD1Ev_nid_postfix(vector.get());
    _ZN6icu_686UStackD1Ev_nid_postfix(stack.get());
    ExpectInt(liveAllocations, 0, "every block from uprv_malloc is released");
    std::puts("guest ICU UVector and UStack object tests passed");
}
