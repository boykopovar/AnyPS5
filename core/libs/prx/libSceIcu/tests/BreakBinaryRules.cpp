#include "prx/libSceIcu/BreakIterator.hpp"
#include "unicode/ubrk.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <source_location>
#include <vector>

#undef ubrk_close
#undef ubrk_first
#undef ubrk_getRuleStatus
#undef ubrk_next
#undef ubrk_setText

namespace {

constexpr char16_t RuleSource[] = u"'ab' {42}; . {9};";
constexpr char16_t Text[] = u"abx\U0001f600";

using GuestIterator = std::unique_ptr<UBreakIterator, decltype(&ubrk_close)>;
using NativeIterator = std::unique_ptr<UBreakIterator, decltype(&ubrk_close_78)>;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Binary break-rule check failed at line %u\n", location.line());
    std::abort();
}

void CheckBoundaries(UBreakIterator* iterator) {
    Require(ubrk_first(iterator) == 0);
    constexpr std::array boundaries{2, 3, 5};
    constexpr std::array tags{42, 9, 9};
    for (std::size_t index = 0; index < boundaries.size(); ++index) {
        Require(ubrk_next(iterator) == boundaries[index]);
        Require(ubrk_getRuleStatus(iterator) == tags[index]);
    }
    Require(ubrk_next(iterator) == UBRK_DONE);
}

void CheckRoundTrip(UBreakIterator* original) {
    UErrorCode nativeStatus = U_ZERO_ERROR;
    const auto size = ubrk_getBinaryRules(original, nullptr, 0, &nativeStatus);
    Require(size > 0 && nativeStatus == U_ZERO_ERROR);
    std::vector<std::uint8_t> native(size);
    Require(ubrk_getBinaryRules(original, native.data(), size, &nativeStatus) == size);
    Require(nativeStatus == U_ZERO_ERROR);

    std::int32_t status = U_ZERO_ERROR;
    GuestIterator fromBinary(ubrk_openBinaryRules_nid_postfix(native.data(), size, Text, -1, &status), ubrk_close);
    Require(fromBinary && status == U_ZERO_ERROR);
    CheckBoundaries(fromBinary.get());
    Require(ubrk_getBinaryRules_nid_postfix(fromBinary.get(), nullptr, 0, &status) == size);
    Require(status == U_ZERO_ERROR);
    std::vector<std::uint8_t> bytes(size + 1, 0xa5);

    Require(ubrk_getBinaryRules_nid_postfix(fromBinary.get(), bytes.data(), size - 1, &status) == size);
    Require(status == U_BUFFER_OVERFLOW_ERROR);
    Require(std::ranges::all_of(bytes, [](auto byte) { return byte == 0xa5; }));

    status = U_ZERO_ERROR;
    Require(ubrk_getBinaryRules_nid_postfix(fromBinary.get(), bytes.data(), size, &status) == size);
    Require(status == U_ZERO_ERROR && bytes.back() == 0xa5 &&
            std::equal(native.begin(), native.end(), bytes.begin()));

    GuestIterator delayedText(ubrk_openBinaryRules_nid_postfix(bytes.data(), size, nullptr, 0, &status), ubrk_close);
    Require(delayedText && status == U_ZERO_ERROR);
    ubrk_setText(delayedText.get(), Text, 5, &status);
    Require(status == U_ZERO_ERROR);
    CheckBoundaries(delayedText.get());

    nativeStatus = U_ZERO_ERROR;
    GuestIterator clone(ubrk_clone(fromBinary.get(), &nativeStatus), ubrk_close);
    Require(clone && nativeStatus == U_ZERO_ERROR);
    fromBinary.reset();
    CheckBoundaries(clone.get());

    std::vector<std::uint8_t> copy(size);
    Require(ubrk_getBinaryRules_nid_postfix(clone.get(), copy.data(), size, &status) == size);
    Require(status == U_ZERO_ERROR && copy == native);

    Require(!ubrk_openBinaryRules_nid_postfix(bytes.data(), size - 1, Text, -1, &status));
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);

    status = U_ZERO_ERROR;
    Require(!ubrk_openBinaryRules_nid_postfix(nullptr, size, Text, -1, &status));
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = U_ZERO_ERROR;
    const std::vector<std::uint8_t> invalidFormat(size);
    Require(!ubrk_openBinaryRules_nid_postfix(invalidFormat.data(), size, Text, -1, &status));
    Require(status == U_INVALID_FORMAT_ERROR);
    status = U_ZERO_ERROR;
    Require(ubrk_getBinaryRules_nid_postfix(clone.get(), nullptr, 1, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = U_ZERO_ERROR;
    Require(ubrk_getBinaryRules_nid_postfix(clone.get(), copy.data(), -1, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = U_ZERO_ERROR;
    Require(ubrk_getBinaryRules_nid_postfix(nullptr, nullptr, 0, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);

    status = U_INTERNAL_PROGRAM_ERROR;
    Require(!ubrk_openBinaryRules_nid_postfix(nullptr, 0, nullptr, 0, &status));
    Require(ubrk_getBinaryRules_nid_postfix(nullptr, nullptr, 0, &status) == 0);
    Require(status == U_INTERNAL_PROGRAM_ERROR);
}

} // namespace

int main() {
    UErrorCode status = U_ZERO_ERROR;
    NativeIterator original(ubrk_openRules(RuleSource, -1, Text, -1, nullptr, &status), ubrk_close_78);
    Require(original && status == U_ZERO_ERROR);
    try {
        CheckRoundTrip(original.get());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Binary break-rule guest calls failed: %s\n", error.what());
        return 1;
    }
    std::puts("ICU binary break rules: guest preflight, round trip, clone, invalid inputs and close passed");
    return 0;
}
