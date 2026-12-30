#include "prx/libSceNKWebKit/include/JscBigIntExports.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

constexpr auto Equal = _ZN3JSC8JSBigInt6equalsEPS0_S1_;
constexpr auto EqualInt = _ZN3JSC8JSBigInt13equalsToInt32Ei;
using Digit = std::uint64_t;

struct Cell608 {
    std::uint64_t header{};
    std::uint32_t length{};
    std::uint8_t negative{};
    Digit digits[2]{};
};

static_assert(offsetof(Cell608, negative) == 12 && offsetof(Cell608, digits) == 16);

struct Cell610 {
    std::uint64_t header{};
    std::uint32_t length{};
    std::uint8_t negative{};
    const Digit* digits{};
};

struct Cell613And616 {
    std::uint64_t header{};
    std::uint32_t length{};
    std::uint32_t hash{};
    std::uint8_t negative{};
    const Digit* digits{};
};

static_assert(sizeof(Cell610) == 24 && offsetof(Cell610, negative) == 12 && offsetof(Cell610, digits) == 16);
static_assert(sizeof(Cell613And616) == 32 && offsetof(Cell613And616, negative) == 16 && offsetof(Cell613And616, digits) == 24);

void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "JSBigInt equality failed at line %u\n", static_cast<unsigned>(where.line()));
    std::abort();
}

void RequireInvalid(auto action, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, where);
}

void CheckInline(std::uint32_t sdk) {
    ProgramSdkVersion::Set(sdk);
    Cell608 a{};
    a.length = 2;
    a.digits[0] = 17;
    a.digits[1] = 1ULL << 53;
    Cell608 b = a;
    Require(Equal(&a, &b) && !EqualInt(&a, 17));
    b.digits[1] ^= 1ULL << 46;
    Require(!Equal(&a, &b));
    a.length = b.length = 1;
    Require(Equal(&a, &b) && EqualInt(&a, 17));
    a.negative = 1;
    Require(!Equal(&a, &b) && EqualInt(&a, -17));

    GuestPages pages;
    constexpr auto firstDigitEnd = offsetof(Cell608, digits) + sizeof(Digit);
    auto* cell = pages.LastBytes(firstDigitEnd);
    b.length = 2;
    std::memcpy(cell, &b, firstDigitEnd);
    pages.MakeReadOnly();
    Require(!Equal(cell, &a));
    a.length = 2;
    a.negative = 0;
    a.digits[0] = 18;
    Require(!Equal(cell, &a));
    RequireInvalid([&] { Equal(cell, &b); });
}

template<typename Cell>
void Check(std::uint32_t sdk) {
    ProgramSdkVersion::Set(sdk);
    GuestPages pages;
    const auto* inaccessible = reinterpret_cast<const Digit*>(pages.LastBytes(0));
    Cell zero{};
    zero.digits = inaccessible;
    Cell other{};
    other.header = 0x12345678;
    if constexpr (requires { other.hash; }) other.hash = 1;
    Require(Equal(&zero, &other) && EqualInt(&zero, 0) && !EqualInt(&zero, 1));
    other.negative = 1;
    Require(!Equal(&zero, &other) && EqualInt(&other, 0));

    Digit magnitude = 17;
    Cell single{};
    single.length = 1;
    single.digits = &magnitude;
    Require(EqualInt(&single, 17) && !EqualInt(&single, -17) && !EqualInt(&single, 0));
    single.negative = 1;
    Require(EqualInt(&single, -17) && !EqualInt(&single, 17) && !EqualInt(&single, -16));
    magnitude = 0x80000000ULL;
    Require(EqualInt(&single, INT32_MIN) && !EqualInt(&single, INT32_MAX));
    single.negative = 0;
    Require(!EqualInt(&single, INT32_MIN));
    magnitude = INT32_MAX;
    Require(EqualInt(&single, INT32_MAX));
    magnitude += 1ULL << 32;
    Require(!EqualInt(&single, INT32_MAX));

    const Digit left[] = {0x1234567800000001ULL, 0, 0x8000000000000001ULL};
    Digit right[] = {left[0], left[1], left[2]};
    Cell a{};
    a.length = 3;
    a.digits = left;
    Cell b = a;
    b.header = 123;
    b.digits = right;
    if constexpr (requires { b.hash; }) b.hash = 17;
    Require(Equal(&a, &b) && Equal(&b, &a) && !EqualInt(&a, 1));
    right[2] ^= 1ULL << 48;
    Require(!Equal(&a, &b));
    right[2] = left[2];
    b.negative = 1;
    Require(!Equal(&a, &b));
    a.negative = 1;
    Require(Equal(&a, &b));
    b.digits = inaccessible;
    b.length = 2;
    Require(!Equal(&a, &b) && !EqualInt(&b, -1));
    b.length = 1;
    Require(!EqualInt(&b, 1));
    RequireInvalid([&] { EqualInt(&b, -1); });
    RequireInvalid([&] { Equal(nullptr, &a); });
    RequireInvalid([&] { Equal(&a, nullptr); });
    RequireInvalid([&] { EqualInt(nullptr, 0); });

    auto* first = pages.LastBytes(sizeof(Digit));
    std::memcpy(first, left, sizeof(Digit));
    pages.MakeReadOnly();
    b.length = a.length;
    b.digits = reinterpret_cast<const Digit*>(first);
    a.digits = right;
    right[0] = 1;
    Require(!Equal(&a, &b));
    a.length = b.length = 16384;
    Require(!Equal(&a, &b));
    a.length = b.length = 16385;
    RequireInvalid([&] { Equal(&a, &b); });
    a.length = b.length = 3;
    right[0] = left[0];
    RequireInvalid([&] { Equal(&a, &b); });
}

}

int main() {
    CheckInline(0x01000000);
    CheckInline(0x02ffffff);
    Check<Cell610>(0x03000000);
    Check<Cell610>(0x05ffffff);
    Check<Cell613And616>(0x06000000);
    Check<Cell613And616>(0x08ffffff);
    Check<Cell613And616>(0x09000000);
    Check<Cell613And616>(0);
    return 0;
}
