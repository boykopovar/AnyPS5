#include "prx/libSceIcu/ErrorCodeObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/errorcode.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

static_assert(sizeof(icu::ErrorCode) == 16);

struct GuestErrorCodeLayout {
    const void* const* vtable;
    std::int32_t errorCode;
};

std::int32_t CustomHandledCode = 0;

void APS5_VABI CustomHandleFailure(const void* self) {
    const auto* ec = static_cast<const GuestErrorCodeLayout*>(self);
    CustomHandledCode = ec->errorCode;
}

const void* const CustomVtable[3] = {
    reinterpret_cast<const void*>(&_ZN6icu_689ErrorCodeD1Ev_nid_postfix),
    reinterpret_cast<const void*>(&_ZN6icu_689ErrorCodeD0Ev_nid_postfix),
    reinterpret_cast<const void*>(&CustomHandleFailure),
};

const void* const BaseVtable[3] = {
    reinterpret_cast<const void*>(&_ZN6icu_689ErrorCodeD1Ev_nid_postfix),
    reinterpret_cast<const void*>(&_ZN6icu_689ErrorCodeD0Ev_nid_postfix),
    reinterpret_cast<const void*>(&_ZNK6icu_689ErrorCode13handleFailureEv_nid_postfix),
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ErrorCodeObject test failed: %s\n", what);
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

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    GuestErrorCodeLayout ec{BaseVtable, 0};
    Expect(std::strcmp(_ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(&ec), "U_ZERO_ERROR") == 0, "errorName for U_ZERO_ERROR");
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&ec);

    ec.errorCode = -124;
    Expect(std::strcmp(_ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(&ec), "U_STRING_NOT_TERMINATED_WARNING") == 0,
           "errorName for warning");
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&ec);

    ec.errorCode = 1;
    Expect(std::strcmp(_ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(&ec), "U_ILLEGAL_ARGUMENT_ERROR") == 0,
           "errorName for U_ILLEGAL_ARGUMENT_ERROR");
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&ec);

    ec.vtable = CustomVtable;
    ec.errorCode = 7;
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&ec);
    Expect(CustomHandledCode == 7, "assertSuccess dispatches to subclass handleFailure");

    Expect(_ZN6icu_689ErrorCode5resetEv_nid_postfix(&ec) == 7, "reset returns previous errorCode");
    Expect(ec.errorCode == 0, "reset clears errorCode");

    CustomHandledCode = 0;
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&ec);
    Expect(CustomHandledCode == 0, "assertSuccess does not invoke handleFailure after reset");

    auto* heapEc = static_cast<GuestErrorCodeLayout*>(uprv_malloc_nid_postfix(sizeof(GuestErrorCodeLayout)));
    Expect(heapEc != nullptr, "allocate heap ErrorCode");
    *heapEc = ec;
    _ZN6icu_689ErrorCodeD0Ev_nid_postfix(heapEc);
    _ZN6icu_689ErrorCodeD0Ev_nid_postfix(nullptr);
    _ZN6icu_689ErrorCodeD1Ev_nid_postfix(&ec);
    _ZN6icu_689ErrorCodeD2Ev_nid_postfix(&ec);

    ExpectThrow([&] { _ZN6icu_689ErrorCode5resetEv_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    Expect(_ZN6icu_689ErrorCode5resetEv_nid_postfix(&ec) == 0 && errno == ERANGE, "errno preserved on reset");
    ExpectThrow([&] { _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(nullptr); }, "null assertSuccess");
    ExpectThrow([&] { _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(nullptr); }, "null errorName");
    GuestErrorCodeLayout badVtable{nullptr, 1};
    ExpectThrow([&] { _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(&badVtable); }, "null vtable in assertSuccess");
    Expect(errno == ERANGE, "errno preserved on throws");

    std::puts("error code object tests passed");
    return 0;
}
