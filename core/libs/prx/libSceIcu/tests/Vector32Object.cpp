#include "prx/libSceIcu/Vector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/VectorObject.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t Warning = -127;
constexpr std::int32_t MaxCapacity = INT32_MAX / 4;

using Icu::Vector32Object;

void Check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::fprintf(stderr, "vector32 object test failed at line %d: %s\n", line, expression);
    std::abort();
}

#define CHECK(expression) Check((expression), #expression, __LINE__)

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

int liveAllocations = 0;
int allocationCalls = 0;
std::size_t lastAllocation = 0;
bool failAllocations = false;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    ++allocationCalls;
    lastAllocation = size;
    if (failAllocations || size > (std::size_t{1} << 40)) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    ++allocationCalls;
    lastAllocation = size;
    return failAllocations ? nullptr : std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

struct Vector {
    Vector32Object object;
    std::int32_t status = Success;

    explicit Vector(std::initializer_list<std::int32_t> values = {}) {
        std::memset(&object, 0xa5, sizeof(object));
        _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(&object, &status);
        CHECK(status == Success);
        for (const std::int32_t value : values) _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(&object, value, object.count, &status);
        CHECK(status == Success);
    }

    ~Vector() {
        _ZN6icu_689UVector32D1Ev_nid_postfix(&object);
    }

    Vector(const Vector&) = delete;
    Vector& operator=(const Vector&) = delete;

    bool Holds(std::initializer_list<std::int32_t> values) const {
        if (object.count != static_cast<std::int32_t>(values.size())) return false;
        std::int32_t index = 0;
        for (const std::int32_t value : values)
            if (object.elements[index++] != value) return false;
        return true;
    }
};

template <typename TFunction>
TFunction Slot(const Vector32Object& object, int index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(object.vtable[index]));
}

void* DynamicClassId(const Vector32Object& object) {
    return Slot<void* (APS5_VABI*)(const void*)>(object, 2)(&object);
}

struct Page {
    static constexpr std::size_t Bytes = 0x4000;
    std::size_t size = Bytes;
    std::int64_t physical = 0;
    std::int32_t* view = nullptr;

    explicit Page(std::size_t size = Bytes) : size(size) {
        CHECK(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, size, 0, 0, &physical) == 0);
        void* address = nullptr;
        CHECK(sceKernelMapDirectMemory(&address, size, 3, 0, physical, 0) == 0);
        view = static_cast<std::int32_t*>(address);
    }

    ~Page() {
        CHECK(sceKernelMunmap(reinterpret_cast<std::uint64_t>(view), size) == 0);
        CHECK(sceKernelReleaseDirectMemory(physical, size) == 0);
    }

    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;

    void Protect(int protection) const {
        CHECK(sceKernelMprotect(view, size, protection) == 0);
    }

    void ProtectSecond(int protection) const {
        CHECK(sceKernelMprotect(view + Bytes / sizeof(std::int32_t), Bytes, protection) == 0);
    }
};

using Constructor = void (APS5_VABI*)(void*, std::int32_t*);
using SizedConstructor = void (APS5_VABI*)(void*, std::int32_t, std::int32_t*);
using Destructor = void (APS5_VABI*)(void*);

void TestLifetime() {
    const int before = liveAllocations;
    const std::pair<Constructor, SizedConstructor> constructors[] = {
        {&_ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix, &_ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix},
        {&_ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix, &_ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix}};
    const Destructor destructors[] = {&_ZN6icu_689UVector32D1Ev_nid_postfix, &_ZN6icu_689UVector32D2Ev_nid_postfix};
    for (int variant = 0; variant < 2; ++variant) {
        const auto [construct, constructSized] = constructors[variant];
        const auto destroy = destructors[variant];
        Vector32Object object;
        std::memset(&object, 0xa5, sizeof(object));
        std::int32_t status = Warning;
        construct(&object, &status);
        CHECK(status == Warning && object.count == 0 && object.capacity == 8 && object.maxCapacity == 0 && object.elements);
        CHECK(lastAllocation == 8 * sizeof(std::int32_t));
        CHECK(DynamicClassId(object) == _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix());
        destroy(&object);
        CHECK(!object.elements && DynamicClassId(object) == _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix());

        for (const auto& [requested, capacity] : {std::pair{3, 3}, {1, 1}, {0, 8}, {-1, 8}, {MaxCapacity, MaxCapacity}}) {
            if (requested == MaxCapacity) failAllocations = true;
            status = IllegalArgument;
            constructSized(&object, requested, &status);
            failAllocations = false;
            CHECK(lastAllocation == static_cast<std::size_t>(capacity) * sizeof(std::int32_t));
            if (requested == MaxCapacity) {
                CHECK(status == MemoryAllocationError && !object.elements && object.capacity == 0);
            } else {
                CHECK(status == IllegalArgument && object.capacity == capacity && object.elements);
            }
            Slot<Destructor>(object, 0)(&object);
            CHECK(!object.elements);
        }

        const int calls = allocationCalls;
        status = Success;
        constructSized(&object, MaxCapacity + 1, &status);
        CHECK(status == Success && allocationCalls == calls && object.capacity == 0 && object.elements);
        _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(&object, 6, 0, &status);
        CHECK(status == Success && object.capacity == 1 && object.count == 1 && object.elements[0] == 6 && lastAllocation == sizeof(std::int32_t));
        destroy(&object);

        construct(&object, nullptr);
        destroy(&object);
        failAllocations = true;
        CHECK(Faults([&] { construct(&object, nullptr); }));
        failAllocations = false;
        CHECK(Faults([&] { construct(nullptr, &status); }));
        CHECK(Faults([&] { constructSized(nullptr, 4, &status); }));
        CHECK(Faults([&] { destroy(nullptr); }));
    }

    for (const bool throughVtable : {false, true}) {
        auto* object = static_cast<Vector32Object*>(uprv_malloc_nid_postfix(sizeof(Vector32Object)));
        std::int32_t status = Success;
        _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(object, 2, &status);
        (throughVtable ? Slot<Destructor>(*object, 1) : &_ZN6icu_689UVector32D0Ev_nid_postfix)(object);
    }
    CHECK(Faults([] { _ZN6icu_689UVector32D0Ev_nid_postfix(nullptr); }));
    CHECK(liveAllocations == before);
    CHECK(_ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix() == _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(nullptr));
    CHECK(_ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix() != _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix());
}

void TestInit() {
    const auto init = [](Vector32Object& object, std::int32_t requested, std::int32_t limit, std::int32_t* status) {
        object = {nullptr, 4, 0, limit, nullptr};
        _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(&object, requested, status);
    };
    Vector32Object object{};
    std::int32_t status = IllegalArgument;
    init(object, 5, 0, &status);
    CHECK(status == IllegalArgument && object.capacity == 5 && object.count == 4 && lastAllocation == 20);
    uprv_free_nid_postfix(object.elements);
    for (const auto& [requested, limit, capacity] : {std::tuple{10, 6, 6}, {0, 6, 6}, {4, 6, 4}, {MaxCapacity + 1, MaxCapacity + 2, 8}, {MaxCapacity + 1, 3, 3}}) {
        status = Success;
        init(object, requested, limit, &status);
        CHECK(status == Success && object.capacity == capacity && object.maxCapacity == limit && lastAllocation == static_cast<std::size_t>(capacity) * 4);
        uprv_free_nid_postfix(object.elements);
    }
    status = Success;
    init(object, MaxCapacity + 1, -3, &status);
    CHECK(status == MemoryAllocationError && !object.elements && object.capacity == 0 && lastAllocation == static_cast<std::size_t>(-12));
    CHECK(Faults([&] { init(object, MaxCapacity + 1, -3, nullptr); }));
    CHECK(Faults([&] { _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(nullptr, 1, &status); }));
}

void TestElements() {
    Vector vector({1, 2});
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 3, 0, &status);
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, -4, 3, &status);
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 9, 5, &status);
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 9, -1, &status);
    CHECK(status == Success && vector.Holds({3, 1, 2, -4}));
    for (const std::int32_t outside : {-1, 4}) _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, 9, outside);
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, -1);
    CHECK(vector.Holds({3, 1, 2, -4}));
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, 7, 0);
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, 8, 3);
    CHECK(vector.Holds({7, 1, 2, 8}));
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 1);
    CHECK(vector.Holds({7, 2, 8}));
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 2);
    CHECK(vector.Holds({7, 2}));
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 5);
    CHECK(vector.Holds({7}));

    status = Warning;
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 5, 1, &status);
    CHECK(status == Warning && vector.Holds({7, 5}));
    status = IllegalArgument;
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 6, 0, &status);
    CHECK(status == IllegalArgument && vector.Holds({6, 7, 5}));
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 4, 0, nullptr);
    CHECK(vector.Holds({4, 6, 7, 5}));
    vector.object.capacity = 4;
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 3, 0, &status);
    CHECK(status == IllegalArgument && vector.Holds({4, 6, 7, 5}));
    CHECK(Faults([&] { _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 3, 0, nullptr); }));
    vector.object.capacity = 8;

    _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(self);
    CHECK(vector.Holds({}) && vector.object.capacity == 8);
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 0);
    CHECK(vector.object.count == -1);
    vector.object.count = 0;

    const Page page;
    std::int32_t* own = vector.object.elements;
    vector.object.elements = page.view;
    vector.object.count = 2;
    page.view[0] = 11;
    page.view[1] = 12;
    page.Protect(1);
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, 1, 2);
    CHECK(Faults([&] { _ZN6icu_689UVector3212setElementAtEii_nid_postfix(self, 1, 1); }));
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 12, 0) == 1);
    page.Protect(0);
    CHECK(Faults([&] { _ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 0, 0); }));
    page.Protect(3);
    vector.object.elements = own;
    vector.object.count = 0;

    const Page pages(2 * Page::Bytes);
    std::int32_t* straddle = pages.view + Page::Bytes / sizeof(std::int32_t) - 2;
    const std::int32_t start[] = {1, 2, 3, 4, 5, 6};
    std::copy(std::begin(start), std::end(start), straddle);
    const std::int32_t ownCapacity = vector.object.capacity;
    vector.object.elements = straddle;
    vector.object.capacity = 6;
    vector.object.count = 4;
    pages.ProtectSecond(1);
    status = Success;
    CHECK(Faults([&] { _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 0); }));
    CHECK(Faults([&] { _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 9, 0, &status); }));
    vector.object.count = 1;
    CHECK(Faults([&] { _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 4); }));
    CHECK(straddle[0] == 1 && straddle[1] == 2 && vector.object.count == 1);
    _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(self, 0);
    CHECK(straddle[0] == 1 && vector.object.count == 0);
    _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(self, 7, 0, &status);
    CHECK(straddle[0] == 7 && straddle[1] == 2 && vector.object.count == 1 && status == Success);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 2);
    CHECK(straddle[1] == 0 && vector.object.count == 2);
    pages.ProtectSecond(3);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 4);
    CHECK(straddle[2] == 0 && straddle[3] == 0 && vector.object.count == 4);
    vector.object.elements = own;
    vector.object.capacity = ownCapacity;
    vector.object.count = 0;

    for (const auto call : {+[](void* object) { _ZN6icu_689UVector3212setElementAtEii_nid_postfix(object, 0, 0); },
                            +[](void* object) { _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(object, 0); },
                            +[](void* object) { _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(object); },
                            +[](void* object) { _ZNK6icu_689UVector327indexOfEii_nid_postfix(object, 0, 0); }})
        CHECK(Faults([&] { call(nullptr); }));
}

void TestCapacity() {
    Vector vector({1, 2, 3, 4, 5, 6, 7, 8});
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    const auto expand = [&](std::int32_t minimum, std::int32_t initial = Success) {
        status = initial;
        return _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(self, minimum, &status);
    };
    CHECK(expand(8) == 1 && status == Success && expand(0) == 1 && vector.object.capacity == 8);
    CHECK(expand(-1) == 0 && status == IllegalArgument);
    CHECK(expand(100, IllegalArgument) == 0 && status == IllegalArgument && vector.object.capacity == 8);
    CHECK(expand(4, Warning) == 1 && status == Warning);
    CHECK(expand(9) == 1 && vector.object.capacity == 16 && lastAllocation == 64);
    CHECK(expand(40) == 1 && vector.object.capacity == 40 && lastAllocation == 160);
    CHECK(expand(MaxCapacity + 1) == 0 && status == IllegalArgument && vector.object.capacity == 40);
    vector.object.capacity = (INT32_MAX - 1) / 2 + 1;
    CHECK(expand(INT32_MAX) == 0 && status == IllegalArgument);
    vector.object.capacity = 40;
    CHECK(vector.Holds({1, 2, 3, 4, 5, 6, 7, 8}));

    vector.object.maxCapacity = 50;
    CHECK(expand(51) == 0 && status == BufferOverflow && vector.object.capacity == 40);
    CHECK(expand(41) == 1 && vector.object.capacity == 50 && lastAllocation == 200);
    vector.object.maxCapacity = 0;
    failAllocations = true;
    CHECK(expand(51) == 0 && status == MemoryAllocationError && vector.object.capacity == 50);
    failAllocations = false;
    CHECK(vector.Holds({1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(Faults([&] { _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(self, 1, nullptr); }));
    CHECK(Faults([&] { _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(nullptr, 1, &status); }));

    const int calls = allocationCalls;
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, MaxCapacity + 1);
    CHECK(vector.object.maxCapacity == 0);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, -5);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 0);
    CHECK(vector.object.maxCapacity == 0 && vector.object.capacity == 50);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 60);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 50);
    CHECK(vector.object.maxCapacity == 50 && vector.object.capacity == 50 && allocationCalls == calls);
    failAllocations = true;
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 20);
    failAllocations = false;
    CHECK(vector.object.maxCapacity == 20 && vector.object.capacity == 50);
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 10);
    CHECK(vector.object.maxCapacity == 10 && vector.object.capacity == 10 && lastAllocation == 40 && vector.Holds({1, 2, 3, 4, 5, 6, 7, 8}));
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, 5);
    CHECK(vector.object.capacity == 5 && vector.Holds({1, 2, 3, 4, 5}));
    _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(self, -1);
    CHECK(vector.object.maxCapacity == 0 && vector.object.capacity == 5);
    CHECK(Faults([] { _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(nullptr, 1); }));

    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, -1);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 3);
    CHECK(vector.Holds({1, 2, 3}));
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 7);
    CHECK(vector.Holds({1, 2, 3, 0, 0, 0, 0}) && vector.object.capacity == 10);
    vector.object.maxCapacity = 9;
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 12);
    CHECK(vector.object.count == 7 && vector.object.capacity == 10);
    vector.object.maxCapacity = 0;
    failAllocations = true;
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 12);
    failAllocations = false;
    CHECK(vector.object.count == 7 && vector.object.capacity == 10);
    _ZN6icu_689UVector327setSizeEi_nid_postfix(self, 10);
    CHECK(vector.Holds({1, 2, 3, 0, 0, 0, 0, 0, 0, 0}));
    CHECK(Faults([] { _ZN6icu_689UVector327setSizeEi_nid_postfix(nullptr, 1); }));
}

void TestSearch() {
    Vector vector({10, 20, 10, 30});
    void* self = &vector.object;
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 10, 0) == 0 && _ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 10, 1) == 2);
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 10, 3) == -1 && _ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 40, 0) == -1);
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 30, 9) == -1);

    std::int32_t* own = vector.object.elements;
    std::int32_t block[] = {77, 88, 10, 20};
    vector.object.elements = block + 2;
    vector.object.count = 2;
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 77, -2) == -2 && _ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 77, 0) == -1);
    CHECK(_ZNK6icu_689UVector327indexOfEii_nid_postfix(self, 10, -2) == 0);
    vector.object.elements = own;
    vector.object.count = 4;

    const Vector all({1, 2, 3});
    const Vector some({3, 1, 3});
    const Vector none({4, 5});
    const Vector empty;
    CHECK(_ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&all.object, &some.object) == 1 && _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&some.object, &all.object) == 0);
    CHECK(_ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&all.object, &empty.object) == 1 && _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&empty.object, &all.object) == 0);
    CHECK(_ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(&all.object, &none.object) == 1 && _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(&all.object, &some.object) == 0);
    CHECK(_ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(&empty.object, &all.object) == 1);

    Vector target({1, 3, 2, 3, 1});
    CHECK(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(&target.object, &none.object) == 0);
    CHECK(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(&target.object, &some.object) == 1 && target.Holds({2, 1}));
    CHECK(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(&target.object, &all.object) == 0);
    CHECK(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(&target.object, &some.object) == 1 && target.Holds({1}));
    CHECK(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(&target.object, &empty.object) == 1 && target.Holds({}));

    Vector self4({1, 2, 3, 4});
    CHECK(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(&self4.object, &self4.object) == 1 && self4.Holds({2, 4}));
    CHECK(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(&self4.object, &self4.object) == 0 && self4.Holds({2, 4}));

    for (const auto call : {+[](const void* left, const void* right) { return _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(left, right); },
                            +[](const void* left, const void* right) { return _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(left, right); },
                            +[](const void* left, const void* right) { return _ZN6icu_689UVector329removeAllERKS0__nid_postfix(const_cast<void*>(left), right); },
                            +[](const void* left, const void* right) { return _ZN6icu_689UVector329retainAllERKS0__nid_postfix(const_cast<void*>(left), right); }}) {
        CHECK(Faults([&] { call(&all.object, nullptr); }));
        CHECK(Faults([&] { call(nullptr, &all.object); }));
    }
}

void TestEqualityAndAssign() {
    Vector first({1, 2});
    const Vector same({1, 2});
    const Vector different({1, 3});
    const Vector longer({1, 2, 3});
    const Vector empty;
    CHECK(_ZNK6icu_689UVector326equalsERKS0__nid_postfix(&first.object, &same.object) == 1);
    CHECK(_ZNK6icu_689UVector326equalsERKS0__nid_postfix(&first.object, &different.object) == 0);
    CHECK(_ZNK6icu_689UVector326equalsERKS0__nid_postfix(&first.object, &longer.object) == 0);
    CHECK(_ZN6icu_689UVector32eqERKS0__nid_postfix(&first.object, &same.object) == 1);
    CHECK(_ZN6icu_689UVector32eqERKS0__nid_postfix(&first.object, &different.object) == 0);
    CHECK(_ZN6icu_689UVector32eqERKS0__nid_postfix(&first.object, &longer.object) == 0);
    CHECK(_ZN6icu_689UVector32eqERKS0__nid_postfix(const_cast<Vector32Object*>(&empty.object), &empty.object) == 1);
    CHECK(Faults([&] { _ZNK6icu_689UVector326equalsERKS0__nid_postfix(&first.object, nullptr); }));
    CHECK(Faults([&] { _ZN6icu_689UVector32eqERKS0__nid_postfix(nullptr, &first.object); }));

    Vector source({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    Vector target({7, 8, 9});
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&target.object, &source.object, &target.status);
    CHECK(target.status == Success && target.object.capacity == 16 && target.Holds({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
    target.status = IllegalArgument;
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&target.object, &first.object, &target.status);
    CHECK(target.status == IllegalArgument && target.Holds({1, 2}));
    Vector small({4});
    small.status = IllegalArgument;
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&small.object, &source.object, &small.status);
    CHECK(small.status == IllegalArgument && small.Holds({4}));
    small.status = Success;
    failAllocations = true;
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&small.object, &source.object, &small.status);
    failAllocations = false;
    CHECK(small.status == MemoryAllocationError && small.Holds({4}));
    small.status = Success;
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&small.object, &empty.object, &small.status);
    CHECK(small.status == Success && small.Holds({}));
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&first.object, &first.object, &first.status);
    CHECK(first.Holds({1, 2}));
    CHECK(Faults([&] { _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&small.object, nullptr, &small.status); }));
    CHECK(Faults([&] { _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&small.object, &source.object, nullptr); }));
}

void TestSortedInsert() {
    Vector vector;
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    for (const std::int32_t value : {5, 1, 9, 5, -3, 9, 0, INT32_MIN, INT32_MAX})
        _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(self, value, &status);
    CHECK(status == Success && vector.Holds({INT32_MIN, -3, 0, 1, 5, 5, 9, 9, INT32_MAX}) && vector.object.capacity == 16);

    Vector ties({1, 3, 3, 5});
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 3, &ties.status);
    CHECK(ties.Holds({1, 3, 3, 3, 5}));
    ties.object.elements[3] = 4;
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 4, &ties.status);
    CHECK(ties.Holds({1, 3, 3, 4, 4, 5}));

    Vector unsorted({8, 2, 6});
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&unsorted.object, 5, &unsorted.status);
    CHECK(unsorted.Holds({8, 2, 5, 6}));

    ties.status = IllegalArgument;
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 0, &ties.status);
    CHECK(ties.status == IllegalArgument && ties.Holds({0, 1, 3, 3, 4, 4, 5}));
    ties.object.maxCapacity = 7;
    ties.status = Success;
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 2, &ties.status);
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 2, &ties.status);
    CHECK(ties.status == BufferOverflow && ties.Holds({0, 1, 2, 3, 3, 4, 4, 5}));
    ties.object.maxCapacity = 0;
    ties.status = Success;
    failAllocations = true;
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 2, &ties.status);
    failAllocations = false;
    CHECK(ties.status == MemoryAllocationError && ties.object.count == 8);
    CHECK(Faults([&] { _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&ties.object, 2, nullptr); }));
    CHECK(Faults([&] { _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(nullptr, 2, &status); }));
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    CHECK(status == Success);
    TestLifetime();
    TestInit();
    TestElements();
    TestCapacity();
    TestSearch();
    TestEqualityAndAssign();
    TestSortedInsert();
    CHECK(liveAllocations == 0);
}
