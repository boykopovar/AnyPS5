#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&_CStrftime_nid_postfix),
                             size_t (APS5_VABI*)(char*, size_t, const char*, const GuestTm*)>);

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "check failed at line %d\n", line);
        std::abort();
    }
}
#define REQUIRE(value) Require((value), __LINE__)

template <typename TAction>
bool Rejects(TAction action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

GuestTm MakeTime() {
    GuestTm time{};
    time.tm_year = 120;
    time.tm_mon = 0;
    time.tm_mday = 1;
    time.tm_hour = 12;
    time.tm_min = 34;
    time.tm_sec = 56;
    time.tm_wday = 3;
    time.tm_yday = 0;
    return time;
}

void TestFormats() {
    const GuestTm time = MakeTime();
    char buffer[64];
    char expected[64];
    std::memset(buffer, '#', sizeof(buffer));
    std::memset(expected, '#', sizeof(expected));

    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y-%m-%d", &time);
    const size_t expectedLength = strftime_nid_postfix(expected, sizeof(expected), "%Y-%m-%d", &time);
    REQUIRE(length == 10);
    REQUIRE(length == expectedLength);
    REQUIRE(std::memcmp(buffer, "2020-01-01", 11) == 0);
    REQUIRE(std::memcmp(buffer, expected, sizeof(buffer)) == 0);

    std::memset(buffer, '#', sizeof(buffer));
    std::memset(expected, '#', sizeof(expected));
    const size_t clockLength = _CStrftime_nid_postfix(buffer, sizeof(buffer), "%H:%M:%S", &time);
    const size_t clockExpected = strftime_nid_postfix(expected, sizeof(expected), "%H:%M:%S", &time);
    REQUIRE(clockLength == 8);
    REQUIRE(clockLength == clockExpected);
    REQUIRE(std::memcmp(buffer, "12:34:56", 9) == 0);
    REQUIRE(std::memcmp(buffer, expected, sizeof(buffer)) == 0);
}

void TestShortBuffer() {
    const GuestTm time = MakeTime();
    char buffer[8];
    std::memset(buffer, '#', sizeof(buffer));
    REQUIRE(_CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y-%m-%d", &time) == 0);
}

void TestZeroCount() {
    const GuestTm time = MakeTime();
    REQUIRE(_CStrftime_nid_postfix(nullptr, 0, "%Y", &time) == 0);
}

void TestNullTime() {
    char buffer[32];
    REQUIRE(Rejects([&] { (void)_CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y", nullptr); }));
}

void TestMatchesLibcNullFormat() {
    const GuestTm time = MakeTime();
    char buffer[128];
    char expected[128];
    std::memset(buffer, '#', sizeof(buffer));
    std::memset(expected, '#', sizeof(expected));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), nullptr, &time);
    const size_t expectedLength = strftime_nid_postfix(expected, sizeof(expected), nullptr, &time);
    REQUIRE(length == expectedLength);
    REQUIRE(length != 0);
    REQUIRE(std::memcmp(buffer, expected, sizeof(buffer)) == 0);
}

void CheckCLocale(const char* format, const char* expected) {
    const GuestTm time = MakeTime();
    char buffer[64];
    std::memset(buffer, '#', sizeof(buffer));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), format, &time);
    REQUIRE(length == std::strlen(expected));
    REQUIRE(std::strcmp(buffer, expected) == 0);
}

void TestCLocaleDateConversions() {
    CheckCLocale("%c", "Wed Jan  1 12:34:56 2020");
    CheckCLocale("%x", "01/01/20");
    CheckCLocale("%X", "12:34:56");
    CheckCLocale("%Ec", "Wed Jan  1 12:34:56 2020");
    CheckCLocale("%Ex", "01/01/20");
    CheckCLocale("%EX", "12:34:56");
    CheckCLocale("%Oc", "Wed Jan  1 12:34:56 2020");
    CheckCLocale("%%c", "%c");
    CheckCLocale("%c|%x|%X", "Wed Jan  1 12:34:56 2020|01/01/20|12:34:56");
}

void SetHostTimeFormat() {
#ifdef _WIN32
    REQUIRE(_putenv_s("ANYPS5_TIME_FORMAT", "host") == 0);
#else
    REQUIRE(setenv("ANYPS5_TIME_FORMAT", "host", 1) == 0);
#endif
}

void ClearHostTimeFormat() {
#ifdef _WIN32
    REQUIRE(_putenv_s("ANYPS5_TIME_FORMAT", "") == 0);
#else
    REQUIRE(unsetenv("ANYPS5_TIME_FORMAT") == 0);
#endif
}

void TestHostTimeFormatIgnored() {
    SetHostTimeFormat();
    TestCLocaleDateConversions();
    char buffer[128];
    std::memset(buffer, '#', sizeof(buffer));
    const GuestTm time = MakeTime();
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), nullptr, &time);
    REQUIRE(length == std::strlen("Wed Jan  1 12:34:56 2020"));
    REQUIRE(std::strcmp(buffer, "Wed Jan  1 12:34:56 2020") == 0);
    ClearHostTimeFormat();
}

void TestUnreadableFormat() {
    const GuestTm time = MakeTime();
    char buffer[32];
    REQUIRE(Rejects([&] { (void)_CStrftime_nid_postfix(buffer, sizeof(buffer), reinterpret_cast<const char*>(0x10), &time); }));
}

void TestLongLiteralFormat() {
    const GuestTm time = MakeTime();
    const std::string format(65536, 'A');
    std::string buffer(65537, '#');
    const size_t length = _CStrftime_nid_postfix(buffer.data(), buffer.size(), format.c_str(), &time);
    REQUIRE(length == 65536);
    REQUIRE(buffer[65536] == '\0');
    REQUIRE(buffer.compare(0, 65536, format) == 0);
}

}

int main() {
    TestFormats();
    TestShortBuffer();
    TestZeroCount();
    TestNullTime();
    TestMatchesLibcNullFormat();
    TestCLocaleDateConversions();
    TestHostTimeFormatIgnored();
    TestUnreadableFormat();
    TestLongLiteralFormat();
    std::puts("guest libc internal cstrftime tests passed");
    return 0;
}
