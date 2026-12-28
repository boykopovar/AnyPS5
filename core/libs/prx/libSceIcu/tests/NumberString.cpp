#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "unicode/utypes.h"
#include "ustrfmt.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {

using Buffer = std::array<char16_t, 80>;
constexpr char16_t Untouched = 0xa55a;

static_assert(std::is_same_v<decltype(&uprv_itou_nid_postfix),
                             std::int32_t (APS5_VABI*)(char16_t*, std::int32_t, std::uint32_t, std::uint32_t, std::int32_t)>);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU number string check failed at line %u\n", location.line());
    std::abort();
}

Buffer Fresh() {
    Buffer buffer;
    buffer.fill(Untouched);
    return buffer;
}

void Expect(std::int32_t capacity, std::uint32_t value, std::uint32_t radix, std::int32_t minWidth, std::u16string_view text,
            bool terminated, std::source_location location = std::source_location::current()) {
    Buffer buffer = Fresh();
    errno = 77;
    Require(uprv_itou_nid_postfix(buffer.data(), capacity, value, radix, minWidth) == static_cast<std::int32_t>(text.size()), location);
    Require(errno == 77, location);
    Require(std::u16string_view(buffer.data(), text.size()) == text, location);
    std::size_t end = text.size();
    if (terminated) Require(buffer[end++] == 0, location);
    for (; end < buffer.size(); ++end) Require(buffer[end] == Untouched, location);
}

void TestResults() {
    Expect(32, 0, 10, 0, u"0", true);
    Expect(32, 1234567890, 10, 0, u"1234567890", true);
    Expect(32, 0xdeadbeef, 16, 0, u"DEADBEEF", true);
    Expect(33, 0xffffffff, 2, 0, u"11111111111111111111111111111111", true);
    Expect(32, 35, 36, 0, u"Z", true);
    Expect(32, 42, 10, 6, u"000042", true);
    Expect(32, 42, 10, -5, u"42", true);
}

void TestCapacity() {
    Expect(4, 1234, 10, 0, u"1234", false);
    Expect(3, 1234, 10, 0, u"234", false);
    Expect(1, 1234, 10, 0, u"4", false);
    Expect(0, 1234, 10, 0, u"4", false);
    Expect(-1, 1234, 10, 0, u"4", false);
    Expect(6, 42, 10, 6, u"000042", false);
    Expect(2, 1234, 10, 6, u"000034", false);
    Expect(5, 7, 1, 0, u"00000", false);
}

void TestAgainstIcu() {
    constexpr std::array<std::uint32_t, 9> values{0, 1, 9, 10, 35, 36, 65535, 0x80000000u, 0xfffffffeu};
    constexpr std::array<std::uint32_t, 8> radixes{1, 2, 8, 10, 16, 36, 40, 0xffffffffu};
    for (const auto value : values)
        for (const auto radix : radixes) {
            for (std::int32_t capacity = -1; capacity <= 40; ++capacity)
                for (std::int32_t minWidth = -1; minWidth <= 40; minWidth += 3) {
                    Buffer expected = Fresh();
                    Buffer actual = Fresh();
                    const auto length = uprv_itou(expected.data(), capacity, value, radix, minWidth);
                    Require(uprv_itou_nid_postfix(actual.data(), capacity, value, radix, minWidth) == length);
                    Require(actual == expected);
                }
        }
}

template <typename Error, typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const Error&) {
        return true;
    }
    return false;
}

void TestRejected() {
    Buffer buffer = Fresh();
    Require(Throws<std::invalid_argument>([] { uprv_itou_nid_postfix(nullptr, 8, 1, 10, 0); }));
    Require(Throws<std::invalid_argument>([&] { uprv_itou_nid_postfix(buffer.data(), 8, 1, 0, 0); }));
    Require(Throws<std::exception>([] { uprv_itou_nid_postfix(reinterpret_cast<char16_t*>(std::uintptr_t{0x10}), 8, 1, 10, 0); }));
    Require(buffer == Fresh());
}

}

int main() {
    TestResults();
    TestCapacity();
    TestAgainstIcu();
    TestRejected();
    return 0;
}
