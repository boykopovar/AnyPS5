#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr auto AssignCharacter = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEaSEc_nid_postfix;
constexpr auto AssignPart = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignERKS5_mm_nid_postfix;
constexpr auto AppendPart = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6appendERKS5_mm_nid_postfix;
constexpr auto InsertRepeated = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6insertEmmc_nid_postfix;
constexpr auto ReplaceTerminated = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE7replaceEmmPKc_nid_postfix;
constexpr auto At = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE2atEm_nid_postfix;
constexpr auto Compare = _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE7compareEPKc_nid_postfix;
constexpr auto ComparePart = _ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE7compareEmmPKc_nid_postfix;
constexpr auto AssignCounted = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKcm_nid_postfix;
constexpr auto Destroy = _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEED2Ev_nid_postfix;
constexpr auto LongToString = _ZNSt3__19to_stringEl_nid_postfix;
constexpr auto UnsignedToString = _ZNSt3__19to_stringEy_nid_postfix;
constexpr auto DoubleToString = _ZNSt3__19to_stringEd_nid_postfix;
constexpr auto ParseLong = _ZNSt3__14stolERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEEPmi_nid_postfix;

constexpr auto npos = std::numeric_limits<std::uint64_t>::max();

void Require(bool condition, const char* failure) {
    if (condition) return;
    std::fprintf(stderr, "libc++ string members: %s\n", failure);
    std::abort();
}

struct alignas(8) GuestString {
    std::array<unsigned char, 24> bytes{};

    GuestString() = default;
    explicit GuestString(std::string_view text) { AssignCounted(&bytes, text.data(), text.size()); }
    GuestString(const GuestString&) = delete;
    GuestString& operator=(const GuestString&) = delete;
    ~GuestString() { Destroy(&bytes); }

    std::uint64_t Field(std::size_t offset) const {
        std::uint64_t value;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }
    bool IsLong() const { return (bytes[0] & 1u) != 0; }
    std::uint64_t Capacity() const { return IsLong() ? Field(0) - 2 : 22; }
    const char* Data() const {
        return IsLong() ? reinterpret_cast<const char*>(Field(16)) : reinterpret_cast<const char*>(bytes.data() + 1);
    }
    void RequireContent(std::string_view expected, const char* failure) const {
        const auto size = IsLong() ? Field(8) : static_cast<std::uint64_t>(bytes[0] >> 1u);
        Require(size == expected.size() && std::memcmp(Data(), expected.data(), expected.size()) == 0 && Data()[size] == '\0', failure);
    }
};

template <typename Error, typename Operation>
void RequireThrows(const GuestString& string, Operation operation, const char* message, const char* failure) {
    const auto before = string.bytes;
    bool thrown = false;
    try {
        operation();
    } catch (const Error& error) {
        using What = const char* (APS5_VABI*)(const std::exception*);
        const auto* const* const vtable = *reinterpret_cast<const void* const* const*>(&error);
        thrown = std::strcmp(reinterpret_cast<What>(const_cast<void*>(vtable[2]))(&error), message) == 0;
    }
    Require(thrown && string.bytes == before, failure);
}

int Sign(int value) { return (value > 0) - (value < 0); }

void CheckEdits(std::string_view initial) {
    const std::string text(initial);
    {
        GuestString string(text);
        const auto capacity = string.Capacity();
        Require(AssignCharacter(&string, 'q') == &string, "character assignment returned the wrong object");
        string.RequireContent("q", "wrong character assignment");
        Require(string.Capacity() == capacity, "character assignment changed the capacity");
        AssignCharacter(&string, '\0');
        string.RequireContent(std::string_view("", 1), "wrong assignment of a zero character");
    }
    const GuestString source(text);
    for (const std::uint64_t position : {std::uint64_t{0}, std::uint64_t{3}, static_cast<std::uint64_t>(text.size())}) {
        for (const std::uint64_t count : {std::uint64_t{0}, std::uint64_t{2}, std::uint64_t{30}, npos}) {
            GuestString string("prefix");
            Require(AssignPart(&string, &source, position, count) == &string, "substring assignment returned the wrong object");
            string.RequireContent(text.substr(position, count), "wrong substring assignment");
            Require(AppendPart(&string, &source, position, count) == &string, "substring append returned the wrong object");
            string.RequireContent(text.substr(position, count) + text.substr(position, count), "wrong substring append");

            GuestString self(text);
            AppendPart(&self, &self, position, count);
            std::string expected = text + text.substr(position, count);
            self.RequireContent(expected, "wrong append of a part of the same string");
            AssignPart(&self, &self, position, count);
            self.RequireContent(expected.substr(position, count), "wrong assignment of a part of the same string");

            GuestString replaced(text);
            Require(ReplaceTerminated(&replaced, position, count, "a replacement") == &replaced, "replacement returned the wrong object");
            expected = text;
            replaced.RequireContent(expected.replace(position, count, "a replacement"), "wrong replacement");
        }
        for (const std::uint64_t count : {0, 1, 60}) {
            GuestString string(text);
            Require(InsertRepeated(&string, position, count, '#') == &string, "insertion returned the wrong object");
            std::string expected = text;
            string.RequireContent(expected.insert(position, count, '#'), "wrong repeated insertion");
        }
    }
    GuestString string(text);
    for (std::uint64_t i = 0; i < text.size(); ++i) Require(At(&string, i) == string.Data() + i, "at returned the wrong address");
    RequireThrows<std::out_of_range>(string, [&] { At(&string, text.size()); }, "basic_string", "at accepted the end position");
    RequireThrows<std::out_of_range>(string, [&] { AssignPart(&string, &source, text.size() + 1, 0); }, "basic_string", "assign accepted an invalid position");
    RequireThrows<std::out_of_range>(string, [&] { AppendPart(&string, &source, text.size() + 1, 0); }, "basic_string", "append accepted an invalid position");
    RequireThrows<std::out_of_range>(string, [&] { InsertRepeated(&string, text.size() + 1, 0, 'x'); }, "basic_string", "insert accepted an invalid position");
    RequireThrows<std::out_of_range>(string, [&] { ReplaceTerminated(&string, text.size() + 1, 0, "x"); }, "basic_string", "replace accepted an invalid position");
    RequireThrows<std::out_of_range>(string, [&] { ComparePart(&string, text.size() + 1, 0, ""); }, "basic_string", "compare accepted an invalid position");
    RequireThrows<std::length_error>(string, [&] { InsertRepeated(&string, 0, npos - 8, 'x'); }, "basic_string", "insert accepted an excessive count");
}

void CheckCompare() {
    std::string large(9001, 'm');
    large[8999] = '\x80';
    const std::string texts[] = {"", "a", "ab", "abc", "abd", "\x80", std::string("a\0b", 3), std::string(30, 'z'), large, large.substr(0, 9000)};
    for (const auto& left : texts) {
        const GuestString string(left);
        for (const auto& right : texts) {
            Require(Sign(Compare(&string, right.c_str())) == Sign(left.compare(right.c_str())), "wrong comparison");
            for (const std::uint64_t position : {0, 1, 2}) {
                if (position > left.size()) continue;
                for (const std::uint64_t count : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{2}, npos}) {
                    Require(Sign(ComparePart(&string, position, count, right.c_str())) == Sign(left.compare(position, count, right.c_str())),
                            "wrong partial comparison");
                }
            }
        }
    }
}

template <typename Operation, typename Value>
void RequireText(Operation operation, Value value, std::string_view expected, std::uint64_t capacity) {
    GuestString string;
    Require(operation(&string, value) == &string, "to_string returned the wrong object");
    string.RequireContent(expected, "wrong to_string text");
    Require(string.Capacity() == capacity, "wrong to_string capacity");
}

void CheckConversions() {
    RequireText(LongToString, std::numeric_limits<std::int64_t>::min(), "-9223372036854775808", 22);
    RequireText(LongToString, std::int64_t{-1}, "-1", 22);
    RequireText(UnsignedToString, std::numeric_limits<std::uint64_t>::max(), "18446744073709551615", 22);
    RequireText(UnsignedToString, std::uint64_t{0}, "0", 22);
    RequireText(DoubleToString, -0.0, "-0.000000", 22);
    RequireText(DoubleToString, 0.1234567, "0.123457", 22);
    RequireText(DoubleToString, 123456789012345.0, "123456789012345.000000", 22);
    RequireText(DoubleToString, -std::numeric_limits<double>::infinity(), "-inf", 22);
    const auto large = [](double value, std::uint64_t capacity) {
        std::array<char, 400> text{};
        Require(snprintf_nid_postfix(text.data(), text.size(), "%f", value) > 22, "a large number has a short text");
        RequireText(DoubleToString, value, text.data(), capacity);
    };
    large(1234567890123456.0, 47);
    large(0x1p130, 47);
    large(0x1p133, 63);
    large(std::numeric_limits<double>::lowest(), 319);

    const auto parse = [](std::string_view input, int base, std::int64_t expected, std::uint64_t consumed) {
        const GuestString string(input);
        std::uint64_t index = 77;
        Require(ParseLong(&string, &index, base) == expected && index == consumed, "wrong stol result");
        Require(ParseLong(&string, nullptr, base) == expected, "wrong stol result without an index");
    };
    parse("  -42xyz", 10, -42, 5);
    parse("0x7fffffffffffffff", 0, std::numeric_limits<std::int64_t>::max(), 18);
    parse("-9223372036854775808", 10, std::numeric_limits<std::int64_t>::min(), 20);
    parse("zz", 36, 1295, 2);
    const GuestString empty("none");
    RequireThrows<std::invalid_argument>(empty, [&] { ParseLong(&empty, nullptr, 10); }, "stol: no conversion", "stol accepted text without a number");
    const GuestString excessive("9223372036854775808");
    RequireThrows<std::out_of_range>(excessive, [&] { ParseLong(&excessive, nullptr, 10); }, "stol: out of range", "stol accepted an excessive number");
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    Require(ApplicationHeapDefault_nid_no_patch(), "the fixture requires the guest heap");
    CheckEdits("short");
    CheckEdits("exactly twenty-two chr");
    CheckEdits("a string that does not fit in the object itself");
    CheckEdits(std::string(5000, 'k') + "end");
    CheckCompare();
    CheckConversions();
    std::puts("libc++ string member checks passed");
    return 0;
}
