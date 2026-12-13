#include "prx/libSceIcu/UnicodeFilterObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr std::int32_t UMatchMismatch = 0;
constexpr std::int32_t UMatchPartial = 1;
constexpr std::int32_t UMatchFull = 2;

using Slot = const void*;

struct FakeFilter {
    const Slot* functorVtable = nullptr;
    const Slot* matcherVtable = nullptr;
    std::int32_t target = U'a';

    static std::int8_t APS5_VABI Contains(const void* self, std::int32_t codePoint) {
        const auto* filter = static_cast<const FakeFilter*>(self);
        return codePoint == filter->target ? 1 : 0;
    }
};

const std::array<Slot, 12> FilterVtable = {
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    reinterpret_cast<Slot>(&_ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix),
    reinterpret_cast<Slot>(&_ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix),
    reinterpret_cast<Slot>(&_ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix),
    reinterpret_cast<Slot>(&FakeFilter::Contains),
    reinterpret_cast<Slot>(&_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix),
    nullptr,
    nullptr,
    nullptr,
};

struct FakeReplaceable {
    const Slot* vtable = nullptr;
    icu::UnicodeString text;

    static std::int32_t APS5_VABI Char32At(const void* self, std::int32_t offset) {
        const auto* rep = static_cast<const FakeReplaceable*>(self);
        return rep->text.char32At(offset);
    }
};

const std::array<Slot, 11> RepVtable = {
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<Slot>(&FakeReplaceable::Char32At),
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "UnicodeFilterObjects test failed: %s\n", what);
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

    alignas(8) std::uint8_t dummyFunctor[16]{};
    Expect(_ZNK6icu_6814UnicodeFunctor9toMatcherEv_nid_postfix(dummyFunctor) == nullptr,
           "UnicodeFunctor::toMatcher returns null");
    Expect(_ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix(dummyFunctor) == nullptr,
           "UnicodeFunctor::toReplacer returns null");

    FakeFilter filter{FilterVtable.data(), nullptr, 0x1F600};
    Expect(_ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(&filter) == &filter.matcherVtable,
           "UnicodeFilter::toMatcher adjusts pointer to secondary UnicodeMatcher subobject");
    Expect(_ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(nullptr) == nullptr,
           "UnicodeFilter::toMatcher preserves nullptr");

    _ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix(&filter, nullptr);

    FakeReplaceable text{RepVtable.data(), icu::UnicodeString(u"\U0001F600b")};
    std::int32_t offset = 0;
    Expect(_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(
               &filter, &text, &offset, text.text.length(), 0) == UMatchFull &&
               offset == 2,
           "forward matches advances offset by UTF-16 code unit count");

    offset = 0;
    FakeReplaceable reverseText{RepVtable.data(), icu::UnicodeString(u"\U0001F600\U0001F600")};
    std::int32_t revOffset = 2;
    Expect(_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(
               &filter, &reverseText, &revOffset, 0, 0) == UMatchFull &&
               revOffset == 0,
           "backward matches backs up across preceding surrogate pair");

    std::int32_t eqOffset = 1;
    Expect(_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(
               &filter, &text, &eqOffset, 1, 1) == UMatchPartial &&
               eqOffset == 1,
           "incremental offset == limit returns U_PARTIAL_MATCH");
    Expect(_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(
               &filter, &text, &eqOffset, 1, 0) == UMatchMismatch,
           "non-incremental offset == limit returns U_MISMATCH");

    _ZN6icu_6814UnicodeFunctorD2Ev_nid_postfix(dummyFunctor);
    _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(dummyFunctor);
    _ZN6icu_6814UnicodeMatcherD2Ev_nid_postfix(dummyFunctor);
    _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(dummyFunctor);
    _ZN6icu_6813UnicodeFilterD2Ev_nid_postfix(&filter);
    _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(&filter);

    for (auto dtor : {_ZN6icu_6814UnicodeFunctorD0Ev_nid_postfix,
                      _ZN6icu_6814UnicodeMatcherD0Ev_nid_postfix,
                      _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix}) {
        void* p = uprv_malloc_nid_postfix(16);
        Expect(p != nullptr, "allocate object");
        dtor(p);
        dtor(nullptr);
    }

    ExpectThrow([&] {
        _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(nullptr, &text, &offset, 1, 0);
    }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(&filter, &text, nullptr, 1, 0);
    }, "null offset throws");
    Expect(errno == ERANGE, "errno preserved on UnicodeFilter throw");

    std::puts("unicode filter objects tests passed");
    return 0;
}
