#include "prx/libSceIcu/StringPair.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t MemoryAllocationError = 7;

struct GuestStringPairView {
    icu::UnicodeString displayName;
    icu::UnicodeString id;
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "StringPair test failed: %s\n", what);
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

    const icu::UnicodeString disp(u"English");
    const icu::UnicodeString id(u"en_US");
    std::int32_t status = Success;

    auto* created = static_cast<GuestStringPairView*>(
        _ZN6icu_6810StringPair6createERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix(&disp, &id, &status));
    Expect(status == Success && created != nullptr && created->displayName == disp && created->id == id,
           "create populates displayName and id");
    Expect(_ZNK6icu_6810StringPair7isBogusEv_nid_postfix(created) == 0, "valid pair is not bogus");
    created->displayName.~UnicodeString();
    created->id.~UnicodeString();
    uprv_free_nid_postfix(created);

    icu::UnicodeString bogus;
    bogus.setToBogus();
    Expect(_ZN6icu_6810StringPair6createERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix(&bogus, &id, &status) == nullptr &&
               status == MemoryAllocationError,
           "create sets U_MEMORY_ALLOCATION_ERROR and frees pair when string is bogus");

    std::int32_t failed = 1;
    Expect(_ZN6icu_6810StringPair6createERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix(&disp, &id, &failed) == nullptr &&
               failed == 1,
           "create returns null on pre-failed status");

    alignas(8) std::uint8_t pairStorage[128]{};
    _ZN6icu_6810StringPairC2ERKNS_13UnicodeStringES3__nid_postfix(pairStorage, &disp, &bogus);
    Expect(_ZNK6icu_6810StringPair7isBogusEv_nid_postfix(pairStorage) == 1, "isBogus detects bogus id");

    ExpectThrow([&] { _ZNK6icu_6810StringPair7isBogusEv_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZN6icu_6810StringPairC1ERKNS_13UnicodeStringES3__nid_postfix(pairStorage, nullptr, &id);
    }, "null string throws");
    Expect(errno == ERANGE, "errno preserved on StringPair throw");

    std::puts("string pair tests passed");
    return 0;
}
