#include "prx/libSceIcu/include/RttiClassIds.hpp"

#include <cstdio>
#include <cstdlib>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&_ZN6icu_686Locale16getStaticClassIDEv_nid_postfix), const void* (APS5_VABI*)()>);

void Require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "ICU RTTI class id test failed at line %d\n", line);
        std::abort();
    }
}

#define CHECK(c) Require((c), __LINE__)

}

int main() {
    const void* locale = _ZN6icu_686Locale16getStaticClassIDEv_nid_postfix();
    const void* parsePosition = _ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix();
    const void* unicodeString = _ZN6icu_6813UnicodeString16getStaticClassIDEv_nid_postfix();
    const void* unicodeSet = _ZN6icu_6810UnicodeSet16getStaticClassIDEv_nid_postfix();
    const void* unicodeFilter = _ZN6icu_6813UnicodeFilter16getStaticClassIDEv_nid_postfix();
    const void* unicodeFunctor = _ZN6icu_6814UnicodeFunctor16getStaticClassIDEv_nid_postfix();

    for (const void* id : {locale, parsePosition, unicodeString, unicodeSet, unicodeFilter, unicodeFunctor})
        CHECK(id != nullptr);

    CHECK(_ZNK6icu_686Locale17getDynamicClassIDEv_nid_postfix() == locale);
    CHECK(_ZNK6icu_6813ParsePosition17getDynamicClassIDEv_nid_postfix() == parsePosition);
    CHECK(_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix() == unicodeString);
    CHECK(_ZNK6icu_6810UnicodeSet17getDynamicClassIDEv_nid_postfix() == unicodeSet);

    const void* ids[] = {locale, parsePosition, unicodeString, unicodeSet, unicodeFilter, unicodeFunctor};
    for (std::size_t i = 0; i < std::size(ids); ++i)
        for (std::size_t j = i + 1; j < std::size(ids); ++j)
            CHECK(ids[i] != ids[j]);

    std::puts("guest ICU RTTI class id tests passed");
}
