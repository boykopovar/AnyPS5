#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/ubrk.h"
#include "unicode/utext.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#undef ubrk_close
#undef ubrk_countAvailable
#undef ubrk_current
#undef ubrk_first
#undef ubrk_following
#undef ubrk_getAvailable
#undef ubrk_getRuleStatus
#undef ubrk_isBoundary
#undef ubrk_last
#undef ubrk_next
#undef ubrk_open
#undef ubrk_preceding
#undef ubrk_previous
#undef ubrk_setText
#undef ubrk_setUText

namespace {

constexpr std::int32_t kIllegalArgument = 1;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "Check failed: %s\n", what);
    std::abort();
}

void TestValidationAndAvailability() {
    std::int32_t status = 0;
    Check(ubrk_open(99, "en_US", nullptr, 0, &status) == nullptr && status == kIllegalArgument,
          "ubrk_open invalid type");

    status = 0;
    Check(ubrk_open(UBRK_WORD, "en_US", nullptr, 5, &status) == nullptr && status == kIllegalArgument,
          "ubrk_open null text with positive length");

    std::int32_t failing = 1;
    Check(ubrk_open(UBRK_WORD, "en_US", nullptr, 0, &failing) == nullptr && failing == 1,
          "ubrk_open prefailed status");

    bool threw = false;
    try {
        ubrk_open(UBRK_WORD, "en_US", nullptr, 0, nullptr);
    } catch (const std::exception&) {
        threw = true;
    }
    Check(threw, "ubrk_open null status throws");

    const std::int32_t availCount = ubrk_countAvailable();
    Check(availCount >= 0, "ubrk_countAvailable non-negative");
    if (availCount > 0) {
        Check(ubrk_getAvailable(0) != nullptr, "ubrk_getAvailable(0)");
    }
    Check(ubrk_getAvailable(-1) == nullptr, "ubrk_getAvailable(-1)");

    ubrk_close(nullptr);
    Check(ubrk_current(nullptr) == UBRK_DONE, "ubrk_current(nullptr)");
    Check(ubrk_next(nullptr) == UBRK_DONE, "ubrk_next(nullptr)");
    Check(ubrk_previous(nullptr) == UBRK_DONE, "ubrk_previous(nullptr)");
    Check(ubrk_first(nullptr) == UBRK_DONE, "ubrk_first(nullptr)");
    Check(ubrk_last(nullptr) == UBRK_DONE, "ubrk_last(nullptr)");
    Check(ubrk_preceding(nullptr, 0) == UBRK_DONE, "ubrk_preceding(nullptr)");
    Check(ubrk_following(nullptr, 0) == UBRK_DONE, "ubrk_following(nullptr)");
    Check(ubrk_isBoundary(nullptr, 0) == 0, "ubrk_isBoundary(nullptr)");
    Check(ubrk_getRuleStatus(nullptr) == 0, "ubrk_getRuleStatus(nullptr)");

    status = 0;
    ubrk_setText(nullptr, u"hi", 2, &status);
    Check(status == kIllegalArgument, "ubrk_setText(nullptr)");

    status = 0;
    ubrk_setUText(nullptr, nullptr, &status);
    Check(status == kIllegalArgument, "ubrk_setUText(nullptr)");
}

void TestBreakIterationIfDataAvailable() {
    const std::u16string sample = u"Hello, world!";
    std::int32_t status = 0;
    UBreakIterator* bi = ubrk_open(UBRK_WORD, "en_US", sample.c_str(), static_cast<std::int32_t>(sample.size()), &status);
    if (!bi) return;

    Check(status == 0, "ubrk_open word status");
    Check(ubrk_first(bi) == 0, "ubrk_first == 0");
    Check(ubrk_current(bi) == 0, "ubrk_current == 0");

    std::vector<std::int32_t> boundaries{0};
    for (std::int32_t pos = ubrk_next(bi); pos != UBRK_DONE; pos = ubrk_next(bi)) {
        boundaries.push_back(pos);
    }
    Check(boundaries.size() >= 2 && boundaries.back() == static_cast<std::int32_t>(sample.size()),
          "ubrk_next reaches end of string");
    Check(ubrk_last(bi) == static_cast<std::int32_t>(sample.size()), "ubrk_last");
    Check(ubrk_previous(bi) < static_cast<std::int32_t>(sample.size()), "ubrk_previous");
    Check(ubrk_isBoundary(bi, 0) == 1, "ubrk_isBoundary(0)");
    Check(ubrk_following(bi, 0) > 0, "ubrk_following(0)");
    Check(ubrk_preceding(bi, static_cast<std::int32_t>(sample.size())) < static_cast<std::int32_t>(sample.size()),
          "ubrk_preceding(end)");
    (void)ubrk_getRuleStatus(bi);

    const std::u16string second = u"One two";
    status = 0;
    ubrk_setText(bi, second.c_str(), static_cast<std::int32_t>(second.size()), &status);
    Check(status == 0 && ubrk_last(bi) == static_cast<std::int32_t>(second.size()), "ubrk_setText");

    UErrorCode utextStatus = U_ZERO_ERROR;
    UText* ut = utext_openUTF8(nullptr, "Alpha beta", 10, &utextStatus);
    Check(ut != nullptr && U_SUCCESS(utextStatus), "utext_openUTF8");
    status = 0;
    ubrk_setUText(bi, ut, &status);
    Check(status == 0 && ubrk_last(bi) == 10, "ubrk_setUText");
    utext_close(ut);

    ubrk_close(bi);
}

}

int main() {
    TestValidationAndAvailability();
    TestBreakIterationIfDataAvailable();
    return 0;
}
