#include "prx/libSceIcu/FullCaseFoldingIterator.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FullCaseFoldingIterator test failed: %s\n", what);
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

    alignas(8) std::uint8_t iterStorage[32]{};
    _ZN6icu_6823FullCaseFoldingIteratorC1Ev_nid_postfix(iterStorage);

    icu::UnicodeString full;
    std::int32_t count = 0;
    bool sawSharpS = false;
    for (;;) {
        const std::int32_t cp =
            _ZN6icu_6823FullCaseFoldingIterator4nextERNS_13UnicodeStringE_nid_postfix(iterStorage, &full);
        if (cp < 0) break;
        ++count;
        if (cp == 0x00DF && full == icu::UnicodeString(u"ss")) {
            sawSharpS = true;
        }
    }
    Expect(count > 100 && sawSharpS, "iterates full case-folding entries including sharp s -> ss");

    icu::UnicodeString untouched(u"keep");
    Expect(_ZN6icu_6823FullCaseFoldingIterator4nextERNS_13UnicodeStringE_nid_postfix(iterStorage, &untouched) < 0 &&
               untouched == icu::UnicodeString(u"keep"),
           "sentinel leaves output string untouched");

    alignas(8) std::uint8_t c2Storage[32]{};
    _ZN6icu_6823FullCaseFoldingIteratorC2Ev_nid_postfix(c2Storage);
    icu::UnicodeString first;
    Expect(_ZN6icu_6823FullCaseFoldingIterator4nextERNS_13UnicodeStringE_nid_postfix(c2Storage, &first) >= 0 &&
               !first.isEmpty(),
           "C2 initializes valid iterator");

    ExpectThrow([&] { _ZN6icu_6823FullCaseFoldingIteratorC1Ev_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZN6icu_6823FullCaseFoldingIterator4nextERNS_13UnicodeStringE_nid_postfix(iterStorage, nullptr);
    }, "null string throws");
    Expect(errno == ERANGE, "errno preserved on FullCaseFoldingIterator throw");

    std::puts("full case folding iterator tests passed");
    return 0;
}
