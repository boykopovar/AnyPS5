#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "unicode/utrace.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>

namespace {

using Buffer = std::array<char, 512>;

static_assert(std::is_same_v<decltype(&utrace_vformat_nid_postfix),
                             std::int32_t (APS5_VABI*)(char*, std::int32_t, std::int32_t, const char*, VaList*)>);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU tracing check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
void RequireThrows(Call call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::exception&) {
        return;
    }
    Require(false, location);
}

struct Record {
    int entries = 0;
    int exits = 0;
    int messages = 0;
    std::int32_t number = 0;
    std::int32_t level = 0;
    std::string format;
    std::string text;
};

std::string FormatList(const char* format, VaList* arguments) {
    Buffer buffer{};
    const auto length = utrace_vformat_nid_postfix(buffer.data(), static_cast<std::int32_t>(buffer.size()), 0, format, arguments);
    Require(length == static_cast<std::int32_t>(std::string_view(buffer.data()).size()) + 1);
    return buffer.data();
}

Record* Target(const void* context) {
    return static_cast<Record*>(const_cast<void*>(context));
}

void APS5_VABI OnEntry(const void* context, std::int32_t number) {
    ++Target(context)->entries;
    Target(context)->number = number;
}

void APS5_VABI OnExit(const void* context, std::int32_t number, const char* format, VaList* arguments) {
    auto& record = *Target(context);
    ++record.exits;
    record.number = number;
    record.format = format;
    record.text = FormatList(format, arguments);
}

void APS5_VABI OnData(const void* context, std::int32_t number, std::int32_t level, const char* format, VaList* arguments) {
    auto& record = *Target(context);
    ++record.messages;
    record.number = number;
    record.level = level;
    record.text = FormatList(format, arguments);
}

void TestLevel() {
    Require(utrace_getLevel_nid_postfix() == utrace_getLevel());
    for (std::int32_t level = -4; level <= 14; ++level) {
        utrace_setLevel(level);
        utrace_setLevel_nid_postfix(level);
        Require(utrace_getLevel_nid_postfix() == utrace_getLevel());
    }
}

void RequireFunctions(const void* context, Icu::TraceEntry entry, Icu::TraceExit exit, Icu::TraceData data,
                      std::source_location location = std::source_location::current()) {
    int marker = 0;
    const void* storedContext = &marker;
    Icu::TraceEntry storedEntry = OnEntry;
    Icu::TraceExit storedExit = OnExit;
    Icu::TraceData storedData = OnData;
    utrace_getFunctions_nid_postfix(&storedContext, &storedEntry, &storedExit, &storedData);
    Require(storedContext == context && storedEntry == entry && storedExit == exit && storedData == data, location);
}

void TestFunctions() {
    RequireFunctions(nullptr, nullptr, nullptr, nullptr);
    utrace_entry_nid_postfix(1);
    utrace_exit_nid_postfix(1, 99);
    utrace_data_nid_postfix(1, 1, nullptr);

    Record record;
    utrace_setFunctions_nid_postfix(&record, OnEntry, OnExit, OnData);
    RequireFunctions(&record, OnEntry, OnExit, OnData);
    utrace_entry_nid_postfix(0x1003);
    Require(record.entries == 1 && record.number == 0x1003);

    utrace_exit_nid_postfix(0x2001, 0);
    Require(record.exits == 1 && record.number == 0x2001 && record.text == "Returns.");
    utrace_exit_nid_postfix(0x2001, 1, -2);
    Require(record.text == "Returns fffffffe.");
    utrace_exit_nid_postfix(0x2001, 0x10, 7);
    Require(record.text == "Returns.  Status = 00000007.");
    utrace_exit_nid_postfix(0x2001, 0x11, 5, 7);
    Require(record.text == "Returns 00000005.  Status = 00000007.");
    utrace_exit_nid_postfix(0x2001, 0x12, 5, reinterpret_cast<void*>(std::uintptr_t{0x1234}));
    Require(record.format == "Returns %d.  Status = %p." && record.text == "Returns 00000005.  Status = 0000000000001234.");
    for (const std::int32_t type : {2, 3, 0x13, -1}) RequireThrows([&] { utrace_exit_nid_postfix(0x2001, type, 0); });
    Require(record.exits == 5);

    utrace_data_nid_postfix(0x3000, 9, "%d %d %d %d %s %l", 1, 2, 3, 4, "five", std::int64_t{6});
    Require(record.messages == 1 && record.number == 0x3000 && record.level == 9);
    Require(record.text == "00000001 00000002 00000003 00000004 five 0000000000000006");

    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
    RequireThrows([&] { utrace_getFunctions_nid_postfix(nullptr, &entry, &exit, &data); });
    RequireThrows([&] { utrace_getFunctions_nid_postfix(&context, nullptr, &exit, &data); });
    RequireThrows([&] { utrace_getFunctions_nid_postfix(&context, &entry, nullptr, &data); });
    RequireThrows([&] { utrace_getFunctions_nid_postfix(&context, &entry, &exit, nullptr); });

    utrace_setLevel_nid_postfix(5);
    u_cleanup_nid_postfix();
    RequireFunctions(nullptr, nullptr, nullptr, nullptr);
    Require(utrace_getLevel_nid_postfix() == -1);
}

void TestNames() {
    for (std::int32_t number = -2; number < 0x5000; ++number)
        Require(std::string_view(utrace_functionName_nid_postfix(number)) == utrace_functionName(number));
    Require(std::string_view(utrace_functionName_nid_postfix(0x1007)) == "ucnv_unload");
    Require(std::string_view(utrace_functionName_nid_postfix(0x4000)) == "[BOGUS Trace Function Number]");
}

template <typename... Arguments>
void Compare(std::source_location location, const char* format, Arguments... arguments) {
    for (const std::int32_t indent : {-1, 0, 3})
        for (std::int32_t capacity = -1; capacity <= 400; ++capacity) {
            Buffer expected;
            Buffer actual;
            expected.fill('\x5a');
            actual.fill('\x5a');
            const auto length = utrace_format(expected.data(), capacity, indent, format, arguments...);
            errno = 77;
            Require(utrace_format_nid_postfix(actual.data(), capacity, indent, format, arguments...) == length, location);
            Require(errno == 77 && actual == expected, location);
        }
}

#define COMPARE(...) Compare(std::source_location::current(), __VA_ARGS__)

void TestFormat() {
    COMPARE("");
    COMPARE("plain text");
    COMPARE("one\ntwo\n\nthree\n");
    COMPARE("100%% %z %");
    COMPARE("<%c%c>", int{'a'}, 0);
    COMPARE("%s|%s", "text\nmore", static_cast<const char*>(nullptr));
    COMPARE("%b %h %d %l", 0x1ff, -2, 0x12345678, std::int64_t{-3});
    COMPARE("%p %p", reinterpret_cast<const void*>(std::uintptr_t{0xfedcba9876543210}), static_cast<const void*>(nullptr));
    COMPARE("%d %d %d %d %d %d", 1, 2, 3, 4, 5, 6);

    const char16_t units[] = {0x41, 0xd83d, 0xde00, 0};
    COMPARE("%S", units, -1);
    COMPARE("%S", units, 2);
    COMPARE("%S", units, -2);
    COMPARE("%S", static_cast<const char16_t*>(nullptr), 3);

    const std::int8_t bytes[] = {1, -2, 3, 0};
    const std::int16_t shorts[] = {1, -2, 3, 0};
    const std::int32_t ints[] = {1, -2, 3, 0};
    const std::int64_t longs[] = {1, -2, 3, 0};
    const char* strings[] = {"one", "two\n", nullptr};
    const char16_t* unitStrings[] = {units, units + 1, nullptr};
    for (const std::int32_t count : {-2, -1, 0, 2, 3}) {
        COMPARE("%vb.", bytes, count);
        COMPARE("%vh.", shorts, count);
        COMPARE("%vd.", ints, count);
        COMPARE("%vl.", longs, count);
        COMPARE("%vc.", "abc", count);
        COMPARE("%vp.", strings, count);
        COMPARE("%vs.", strings, count);
        COMPARE("%vS.", unitStrings, count);
        COMPARE("%vz.", ints, count);
        COMPARE("%vd.", static_cast<const std::int32_t*>(nullptr), count);
    }
    COMPARE("%v", ints, 2);

    Buffer buffer{};
    const char* unreadable = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    Require(utrace_format_nid_postfix(nullptr, 0, 0, "%d", 1) == 9);
    RequireThrows([&] { utrace_format_nid_postfix(buffer.data(), 512, 0, "%l%vz", std::int64_t{1}, ints, -1); });
    RequireThrows([&] { utrace_format_nid_postfix(buffer.data(), 512, 0, nullptr); });
    RequireThrows([&] { utrace_format_nid_postfix(buffer.data(), 512, 0, unreadable); });
    RequireThrows([&] { utrace_format_nid_postfix(buffer.data(), 512, 0, "%s", unreadable); });
    RequireThrows([&] { utrace_format_nid_postfix(nullptr, 512, 0, "text"); });
    RequireThrows([&] { utrace_vformat_nid_postfix(buffer.data(), 512, 0, "text", nullptr); });
    Require(buffer == Buffer{});
}

}

int main() {
    TestLevel();
    TestFunctions();
    TestNames();
    TestFormat();
    return 0;
}
