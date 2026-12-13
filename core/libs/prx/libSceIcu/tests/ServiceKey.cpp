#include "prx/libSceIcu/ServiceKey.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

struct KeyStorage {
    alignas(8) std::uint8_t bytes[72]{};
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ServiceKey test failed: %s\n", what);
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

    const icu::UnicodeString shortId(u"en_US");
    KeyStorage key;
    _ZN6icu_6813ICUServiceKeyC1ERKNS_13UnicodeStringE_nid_postfix(&key, &shortId);

    const auto* storedId = static_cast<const icu::UnicodeString*>(_ZNK6icu_6813ICUServiceKey5getIDEv_nid_postfix(&key));
    Expect(storedId != nullptr && *storedId == shortId, "getID matches constructor id");

    icu::UnicodeString canonical(u"k:");
    Expect(_ZNK6icu_6813ICUServiceKey11canonicalIDERNS_13UnicodeStringE_nid_postfix(&key, &canonical) == &canonical &&
               canonical == icu::UnicodeString(u"k:en_US"),
           "canonicalID appends id");

    icu::UnicodeString current;
    Expect(_ZNK6icu_6813ICUServiceKey9currentIDERNS_13UnicodeStringE_nid_postfix(&key, &current) == &current &&
               current == icu::UnicodeString(u"en_US"),
           "currentID returns canonicalID");

    icu::UnicodeString desc(u"p");
    Expect(_ZNK6icu_6813ICUServiceKey17currentDescriptorERNS_13UnicodeStringE_nid_postfix(&key, &desc) == &desc &&
               desc == icu::UnicodeString(u"p/en_US"),
           "currentDescriptor appends / + currentID");

    icu::UnicodeString prefResult(u"base");
    Expect(_ZNK6icu_6813ICUServiceKey6prefixERNS_13UnicodeStringE_nid_postfix(&key, &prefResult) == &prefResult &&
               prefResult == icu::UnicodeString(u"base"),
           "prefix leaves string unchanged");

    Expect(_ZN6icu_6813ICUServiceKey8fallbackEv_nid_postfix(&key) == 0, "fallback returns false");
    Expect(_ZNK6icu_6813ICUServiceKey12isFallbackOfERKNS_13UnicodeStringE_nid_postfix(&key, &shortId) == 1,
           "isFallbackOf matches equal id");
    const icu::UnicodeString other(u"fr_FR");
    Expect(_ZNK6icu_6813ICUServiceKey12isFallbackOfERKNS_13UnicodeStringE_nid_postfix(&key, &other) == 0,
           "isFallbackOf rejects different id");

    icu::UnicodeString withSlash(u"collation/en_US");
    Expect(_ZN6icu_6813ICUServiceKey11parsePrefixERNS_13UnicodeStringE_nid_postfix(&withSlash) == &withSlash &&
               withSlash == icu::UnicodeString(u"collation"),
           "parsePrefix keeps prefix before slash");
    icu::UnicodeString noSlash(u"plain");
    Expect(_ZN6icu_6813ICUServiceKey11parsePrefixERNS_13UnicodeStringE_nid_postfix(&noSlash) == &noSlash &&
               noSlash.isEmpty(),
           "parsePrefix clears when slash missing");
    icu::UnicodeString suffixInput(u"collation/en_US");
    Expect(_ZN6icu_6813ICUServiceKey11parseSuffixERNS_13UnicodeStringE_nid_postfix(&suffixInput) == &suffixInput &&
               suffixInput == icu::UnicodeString(u"en_US"),
           "parseSuffix keeps suffix after slash");

    const void* staticId = _ZN6icu_6813ICUServiceKey16getStaticClassIDEv_nid_postfix();
    Expect(staticId != nullptr && _ZNK6icu_6813ICUServiceKey17getDynamicClassIDEv_nid_postfix(&key) == staticId,
           "static and dynamic class IDs match");

    _ZN6icu_6813ICUServiceKeyD1Ev_nid_postfix(&key);

    const icu::UnicodeString longId(u"very_long_service_key_identifier_exceeding_stack_capacity_27");
    void* heapKey = uprv_malloc_nid_postfix(sizeof(KeyStorage));
    Expect(heapKey != nullptr, "allocate heap service key");
    _ZN6icu_6813ICUServiceKeyC2ERKNS_13UnicodeStringE_nid_postfix(heapKey, &longId);
    icu::UnicodeString longOut;
    _ZNK6icu_6813ICUServiceKey9currentIDERNS_13UnicodeStringE_nid_postfix(heapKey, &longOut);
    Expect(longOut == longId, "long heap-backed key preserves string");
    _ZN6icu_6813ICUServiceKeyD0Ev_nid_postfix(heapKey);
    _ZN6icu_6813ICUServiceKeyD0Ev_nid_postfix(nullptr);

    ExpectThrow([&] { _ZNK6icu_6813ICUServiceKey5getIDEv_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] { _ZN6icu_6813ICUServiceKey11parsePrefixERNS_13UnicodeStringE_nid_postfix(nullptr); },
                "null parsePrefix throws");
    Expect(errno == ERANGE, "errno preserved on ICUServiceKey throw");

    std::puts("service key tests passed");
    return 0;
}
