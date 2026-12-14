#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc string parser check failed at line %u\n", location.line());
    std::abort();
}

template<class Function>
void RequireGuestFault(Function function, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        function();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Require(faulted, location);
}

WebRtcOptionalInt64 Signed(std::string_view text, int base) {
    return _ZN3rtc25string_to_number_internal11ParseSignedENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(
        text.data(), text.size(), base);
}

WebRtcOptionalFloat Float(std::string_view text) {
    return _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(
        text.data(), text.size());
}

void RequireSigned(std::string_view text, int base, std::int64_t expected, std::source_location location = std::source_location::current()) {
    *__error_nid_postfix() = 77;
    const WebRtcOptionalInt64 result = Signed(text, base);
    Require(result.engaged && result.value == expected && *__error_nid_postfix() == 0, location);
}

void RequireNoSigned(std::string_view text, int base, std::source_location location = std::source_location::current()) {
    Require(!Signed(text, base).engaged, location);
}

void RequireFloat(std::string_view text, float expected, std::source_location location = std::source_location::current()) {
    *__error_nid_postfix() = 77;
    const WebRtcOptionalFloat result = Float(text);
    Require(result.engaged && result.storage.value == expected && *__error_nid_postfix() == 0, location);
}

void RequireNoFloat(std::string_view text, std::source_location location = std::source_location::current()) {
    Require(!Float(text).engaged, location);
}

void TestParseSigned() {
    RequireSigned("0", 10, 0);
    RequireSigned("123", 10, 123);
    RequireSigned("-42", 10, -42);
    RequireSigned("0x1f", 16, 31);
    RequireSigned("0x1F", 0, 31);
    RequireSigned("017", 0, 15);
    RequireSigned("017", 10, 17);
    RequireSigned("1z", 36, 71);
    RequireNoSigned("z", 36);
    RequireSigned("9223372036854775807", 10, std::numeric_limits<std::int64_t>::max());
    RequireSigned("-9223372036854775808", 10, std::numeric_limits<std::int64_t>::min());
    RequireNoSigned("", 10);
    RequireNoSigned("-", 10);
    RequireNoSigned("+5", 10);
    RequireNoSigned(" 5", 10);
    RequireNoSigned("12a", 10);
    RequireNoSigned("19", 8);
    RequireNoSigned("9223372036854775808", 10);
    RequireNoSigned("-9223372036854775809", 10);
    RequireNoSigned(std::string_view("1\0", 2), 10);
    RequireNoSigned("0x", 16);
}

void TestParseFloatingPoint() {
    RequireFloat("1.5", 1.5f);
    RequireFloat("-0.25", -0.25f);
    RequireFloat("1e3", 1000.0f);
    RequireFloat(" 2", 2.0f);
    RequireFloat("0x1p-2", 0.25f);
    const WebRtcOptionalFloat infinity = Float("inf");
    Require(infinity.engaged && std::isinf(infinity.storage.value));
    RequireNoFloat("");
    RequireNoFloat(std::string_view("\0", 1));
    RequireNoFloat(std::string_view("1\0", 2));
    RequireNoFloat("1.5x");
    RequireNoFloat("abc");
    RequireNoFloat("1e50");
}

}

void TestUnreadableView() {
    constexpr std::size_t huge = std::numeric_limits<std::size_t>::max();
    RequireGuestFault([&] {
        _ZN3rtc25string_to_number_internal11ParseSignedENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(nullptr, huge, 10);
    });
    RequireGuestFault([&] {
        _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(
            "1", huge);
    });
    RequireGuestFault([&] {
        _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(
            nullptr, 1);
    });
    GuardedBuffer buffer;
    char* text = buffer.At<char>(4000);
    std::memset(text, '7', 4000);
    RequireGuestFault([&] {
        _ZN3rtc25string_to_number_internal11ParseSignedENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(text, 4001, 10);
    });
    RequireGuestFault([&] {
        _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(
            text, 10000);
    });
}

int main() {
    TestParseSigned();
    TestParseFloatingPoint();
    TestUnreadableView();
    std::puts("libwebrtc string parser tests passed");
    return 0;
}
