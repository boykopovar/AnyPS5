#include "prx/libSceIcu/ParsePositionObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/parsepos.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

static_assert(sizeof(icu::ParsePosition) == 16);

struct GuestParsePositionLayout {
    const void* const* vtable;
    std::int32_t index;
    std::int32_t errorIndex;
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ParsePositionObject test failed: %s\n", what);
    std::abort();
}

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    Expect(false, what);
}

std::int32_t RemainingAllocations = -1;

void* APS5_VABI CountingAlloc(const void*, std::size_t n) {
    if (RemainingAllocations == 0) return nullptr;
    if (RemainingAllocations > 0) --RemainingAllocations;
    return std::malloc(n);
}

void* APS5_VABI CountingRealloc(const void*, void* p, std::size_t n) {
    return std::realloc(p, n);
}

void APS5_VABI CountingFree(const void*, void* p) {
    std::free(p);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    GuestParsePositionLayout pos{nullptr, 42, 7};
    void* cloned = _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&pos);
    Expect(cloned != nullptr && cloned != &pos, "clone allocates distinct copy");

    GuestParsePositionLayout copied{};
    std::memcpy(&copied, cloned, sizeof(copied));
    Expect(copied.index == 42 && copied.errorIndex == 7, "clone copies index and errorIndex");
    Expect(copied.vtable != nullptr, "clone populates vtable");

    using VtableDtor = void (APS5_VABI*)(void*);
    using VtableClassId = void* (APS5_VABI*)(const void*);
    Expect(reinterpret_cast<VtableClassId>(const_cast<void*>(copied.vtable[2]))(cloned) ==
               _ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix(),
           "vtable dynamic class ID matches static class ID");

    reinterpret_cast<VtableDtor>(const_cast<void*>(copied.vtable[1]))(cloned);

    auto* heapDirect = static_cast<GuestParsePositionLayout*>(uprv_malloc_nid_postfix(sizeof(GuestParsePositionLayout)));
    Expect(heapDirect != nullptr, "allocate heap ParsePosition");
    *heapDirect = pos;
    _ZN6icu_6813ParsePositionD0Ev_nid_postfix(heapDirect);

    _ZN6icu_6813ParsePositionD2Ev_nid_postfix(&pos);
    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(&pos);
    _ZN6icu_6813ParsePositionD0Ev_nid_postfix(nullptr);

    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, CountingAlloc, CountingRealloc, CountingFree, &status);
    Expect(status == 0, "install OOM allocator");
    RemainingAllocations = 0;
    Expect(_ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&pos) == nullptr, "clone returns nullptr on OOM");
    RemainingAllocations = -1;
    u_cleanup_nid_postfix();

    ExpectThrow([&] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    void* c2 = _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&pos);
    Expect(c2 != nullptr && errno == ERANGE, "errno preserved on clone");
    _ZN6icu_6813ParsePositionD0Ev_nid_postfix(c2);
    ExpectThrow([&] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(nullptr); }, "clone null");
    Expect(errno == ERANGE, "errno preserved on throw");

    std::puts("parse position object tests passed");
    return 0;
}
