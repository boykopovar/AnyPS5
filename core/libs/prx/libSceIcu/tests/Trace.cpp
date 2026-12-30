#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Trace.hpp"
#include "unicode/utrace.h"
#include "utracimp.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU trace check failed at line %u\n", location.line());
    std::abort();
}

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

constexpr std::int32_t BufferSize = 512;
constexpr char Untouched = '\x7e';

template<typename... TArguments>
void ExpectAsUpstream(const char* format, TArguments... arguments) {
    for (const std::int32_t indent : {0, 1, 5, -3})
        for (const std::int32_t capacity : {-1, 0, 1, 2, 3, 7, 8, 9, 17, 40, BufferSize}) {
            std::array<char, BufferSize> expected;
            std::array<char, BufferSize> actual;
            expected.fill(Untouched);
            actual.fill(Untouched);
            errno = 1234;
            const auto length = utrace_format_nid_postfix(actual.data(), capacity, indent, format, arguments...);
            Require(errno == 1234);
            if (length != ::utrace_format(expected.data(), capacity, indent, format, arguments...) || expected != actual) {
                std::fprintf(stderr, "\"%s\" with capacity %d and indent %d differs from ICU\n", format, capacity, indent);
                std::abort();
            }
        }
}

template<typename... TArguments>
std::string Formatted(std::int32_t indent, const char* format, TArguments... arguments) {
    std::array<char, BufferSize> buffer;
    buffer.fill(Untouched);
    const auto length = utrace_format_nid_postfix(buffer.data(), BufferSize, indent, format, arguments...);
    Require(length > 0 && length < BufferSize && buffer[length - 1] == 0 && buffer[length] == Untouched);
    Require(utrace_format_nid_postfix(nullptr, 0, indent, format, arguments...) >= length);
    return std::string(buffer.data(), length - 1);
}

void CheckFormat() {
    const auto* const pointer = reinterpret_cast<const void*>(std::uintptr_t{0x0123456789abcdef});
    Require(Formatted(0, "") == "");
    Require(Formatted(3, "") == "   ");
    Require(Formatted(0, "100%% %q %") == "100% q %");
    Require(Formatted(0, "%c%s|%s", 'x', "text", static_cast<const char*>(nullptr)) == "xtext|*NULL*");
    Require(Formatted(0, "%b %h %d", -1, 0x12345, 0x89abcdef) == "ff 2345 89abcdef");
    Require(Formatted(0, "%l %p", std::int64_t{-2}, pointer) == "fffffffffffffffe 0123456789abcdef");
    Require(Formatted(0, "%S|%S|%S", u"ab", 1, u"\uffff", -1, static_cast<const char16_t*>(nullptr), 4) == "0061 |ffff 0000 |*NULL*");
    Require(Formatted(2, "one\ntwo%s", "\nthree") == "  one\n  two\n  three");
    Require(Formatted(2, "%d\n%d", 1, 2) == "00000001\n00000002");
    const std::int16_t halves[] = {1, -1, 0, 7};
    Require(Formatted(0, "%vh|%vh", halves, 2, halves, -1) == "0001 ffff [00000002]|0001 ffff 0000 [ffffffff]");
    const char* const texts[] = {"a", "bc", nullptr};
    Require(Formatted(1, "%vs", texts, -1) == " a\n bc\n *NULL*\n [ffffffff]");
    Require(Formatted(0, "%vd", static_cast<const std::int32_t*>(nullptr), 9) == "*NULL* [00000009]");

    ExpectAsUpstream("");
    ExpectAsUpstream("plain text\nin two lines");
    ExpectAsUpstream("\n\n%%%");
    ExpectAsUpstream("%c%c%c.", 0, 'a', '\n');
    ExpectAsUpstream("%s%s", "", "after an empty string");
    ExpectAsUpstream("%s\n%s", "first\nsecond\n", static_cast<const char*>(nullptr));
    ExpectAsUpstream("%b %h %d %l", 0x1ff, 0x1ffff, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int64_t>::min());
    ExpectAsUpstream("%d %d %d %d %d %l %s %p", 1, 2, 3, 4, 5, std::int64_t{6}, "seven", pointer);
    ExpectAsUpstream("%S %S", u"text", 3, u"terminated", -1);

    const char bytes[] = {1, -2, 0, 3};
    const std::int32_t words[] = {1, -2, 0, 3};
    const std::int64_t longs[] = {1, -2, 0, 3};
    const void* const pointers[] = {pointer, bytes, nullptr, words};
    const char16_t* const wide[] = {u"ab", u"", nullptr, u"c"};
    for (const std::int32_t count : {-2, -1, 0, 1, 4}) {
        ExpectAsUpstream("a%vb", bytes, count);
        ExpectAsUpstream("%vh", halves, count);
        ExpectAsUpstream("%vd.", words, count);
        ExpectAsUpstream("%vl", longs, count);
        ExpectAsUpstream("%vp", pointers, count);
        ExpectAsUpstream("%vc", bytes, count);
        ExpectAsUpstream("%vS", wide, count);
        ExpectAsUpstream("%vs", texts, count < 0 ? count : count / 2);
        ExpectAsUpstream("%vx.", bytes, count);
        ExpectAsUpstream("%v", bytes, count);
    }
}

void CheckArguments() {
    std::array<std::uint64_t, 6> registers{0, 0, 0, 0, 0xffffffff00000005, 6};
    std::array<std::uint64_t, 2> overflow{7, 8};
    VaList list{32, 48, overflow.data(), registers.data()};
    std::array<char, 64> buffer{};
    Require(utrace_vformat_nid_postfix(buffer.data(), 64, 0, "%b%b%b", &list) == 7);
    Require(std::strcmp(buffer.data(), "050607") == 0);
    Require(list.gp_offset == 48 && list.fp_offset == 48 && list.overflow_arg_area == overflow.data() + 1 && list.reg_save_area == registers.data());
    Require(utrace_vformat_nid_postfix(buffer.data(), 64, 0, "%b", &list) == 3);
    Require(std::strcmp(buffer.data(), "08") == 0);
    Require(utrace_vformat_nid_postfix(buffer.data(), 64, 0, "no argument", nullptr) == 12);
}

struct Calls {
    std::string text;
};

void Record(const void* context, const char* kind, std::int32_t function, const char* format, VaList* arguments) {
    auto& text = static_cast<Calls*>(const_cast<void*>(context))->text;
    text += std::string(kind) + " " + std::to_string(function);
    if (format) {
        std::array<char, 128> buffer{};
        Require(utrace_vformat_nid_postfix(buffer.data(), 128, 1, format, arguments) <= 128);
        text += buffer.data();
    }
    text += ";";
}

void APS5_VABI Entry_nid_no_patch(const void* context, std::int32_t function) {
    Record(context, "entry", function, nullptr, nullptr);
}

void APS5_VABI Exit_nid_no_patch(const void* context, std::int32_t function, const char* format, VaList* arguments) {
    Record(context, "exit", function, format, arguments);
}

void APS5_VABI Data_nid_no_patch(const void* context, std::int32_t function, std::int32_t level, const char* format, VaList* arguments) {
    Record(context, level == UTRACE_WARNING ? "warning" : "data", function, format, arguments);
}

struct Installed {
    const void* context = "not read";
    Icu::TraceEntry entry = Entry_nid_no_patch;
    Icu::TraceExit exit = Exit_nid_no_patch;
    Icu::TraceData data = Data_nid_no_patch;

    Installed() { utrace_getFunctions_nid_postfix(&context, &entry, &exit, &data); }
    bool Empty() const { return !context && !entry && !exit && !data; }
};

void CheckFunctions() {
    Require(Installed().Empty());
    utrace_entry_nid_postfix(1);
    utrace_exit_nid_postfix(1, 99);
    utrace_data_nid_postfix(1, UTRACE_ERROR, nullptr);

    Calls calls;
    utrace_setFunctions_nid_postfix(&calls, Entry_nid_no_patch, Exit_nid_no_patch, Data_nid_no_patch);
    const Installed installed;
    Require(installed.context == &calls && installed.entry == Entry_nid_no_patch && installed.exit == Exit_nid_no_patch && installed.data == Data_nid_no_patch);
    utrace_entry_nid_postfix(UTRACE_UCNV_OPEN);
    utrace_data_nid_postfix(2, UTRACE_WARNING, "%s %d %d %d %l", "five", 1, 2, 3, std::int64_t{4});
    utrace_data_nid_postfix(3, UTRACE_VERBOSE, "plain");
    utrace_exit_nid_postfix(4, UTRACE_EXITV_NONE);
    utrace_exit_nid_postfix(5, UTRACE_EXITV_I32, 16);
    utrace_exit_nid_postfix(6, UTRACE_EXITV_STATUS, 7);
    utrace_exit_nid_postfix(7, UTRACE_EXITV_I32 | UTRACE_EXITV_STATUS, 16, -128);
    utrace_exit_nid_postfix(8, UTRACE_EXITV_PTR | UTRACE_EXITV_STATUS, reinterpret_cast<void*>(std::uintptr_t{0x1234}), reinterpret_cast<void*>(std::uintptr_t{0x56}));
    Require(calls.text ==
        "entry 4096;"
        "warning 2 five 00000001 00000002 00000003 0000000000000004;"
        "data 3 plain;"
        "exit 4 Returns.;"
        "exit 5 Returns 00000010.;"
        "exit 6 Returns.  Status = 00000007.;"
        "exit 7 Returns 00000010.  Status = ffffff80.;"
        "exit 8 Returns 00001234.  Status = 0000000000000056.;");
    for (const std::int32_t returnType : {UTRACE_EXITV_PTR + 0, UTRACE_EXITV_BOOL + 0, UTRACE_EXITV_BOOL | UTRACE_EXITV_STATUS, 0x20, -1})
        Require(Faults([&] { utrace_exit_nid_postfix(1, returnType, 1, 2); }));

    utrace_setFunctions_nid_postfix(&calls, nullptr, Exit_nid_no_patch, nullptr);
    calls.text.clear();
    utrace_entry_nid_postfix(1);
    utrace_data_nid_postfix(1, UTRACE_ERROR, "unused");
    utrace_exit_nid_postfix(9, UTRACE_EXITV_NONE);
    Require(calls.text == "exit 9 Returns.;");
}

void CheckLevel() {
    Require(utrace_getLevel_nid_postfix() == UTRACE_ERROR);
    for (const auto& [level, stored] : {std::array{-1, -1}, {0, 0}, {4, 4}, {9, 9}, {10, 9}, {-2, -1},
             {std::numeric_limits<std::int32_t>::max(), 9}, {std::numeric_limits<std::int32_t>::min(), -1}}) {
        utrace_setLevel_nid_postfix(level);
        Require(utrace_getLevel_nid_postfix() == stored);
    }
}

void CheckNames() {
    const auto named = [](std::int32_t function, const char* name) { Require(std::strcmp(utrace_functionName_nid_postfix(function), name) == 0); };
    constexpr const char* Unknown = "[BOGUS Trace Function Number]";
    named(-1, Unknown);
    named(0, "u_init");
    named(1, "u_cleanup");
    named(2, Unknown);
    named(0x1000, "ucnv_open");
    named(0x1007, "ucnv_unload");
    named(0x1008, Unknown);
    named(0x2000, "ucol_open");
    named(0x2008, "ucol_strcollUTF8");
    named(0x2009, Unknown);
    named(0x3000, "resc");
    named(0x3003, "res-open");
    named(0x3004, Unknown);
    named(0x4000, Unknown);
}

void CheckFaults() {
    std::array<char, 16> buffer{};
    auto* const unmapped = reinterpret_cast<char*>(~std::uintptr_t{0xFFF});
    const std::int32_t word = 1;
    Require(Faults([&] { utrace_format_nid_postfix(buffer.data(), 16, 0, nullptr); }));
    Require(Faults([&] { utrace_format_nid_postfix(buffer.data(), 16, 0, unmapped); }));
    Require(Faults([&] { utrace_format_nid_postfix(nullptr, 1, 0, ""); }));
    Require(Faults([&] { utrace_format_nid_postfix(unmapped, 1, 0, "text"); }));
    Require(Faults([&] { utrace_format_nid_postfix(buffer.data(), 16, 0, "%s", unmapped); }));
    Require(Faults([&] { utrace_format_nid_postfix(buffer.data(), 16, 0, "%S", unmapped, 1); }));
    Require(Faults([&] { utrace_format_nid_postfix(buffer.data(), 16, 0, "%vd", unmapped, 1); }));
    Require(Faults([&] { utrace_vformat_nid_postfix(buffer.data(), 16, 0, "%d", nullptr); }));
    Require(utrace_format_nid_postfix(unmapped, 0, 0, "%S%vd", unmapped, 0, unmapped, 0) == 11);
    Require(utrace_format_nid_postfix(nullptr, -1, 0, "%d", word) == 9);
    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
    Require(Faults([&] { utrace_getFunctions_nid_postfix(nullptr, &entry, &exit, &data); }));
    Require(Faults([&] { utrace_getFunctions_nid_postfix(&context, nullptr, &exit, &data); }));
    Require(Faults([&] { utrace_getFunctions_nid_postfix(&context, &entry, nullptr, &data); }));
    Require(Faults([&] { utrace_getFunctions_nid_postfix(&context, &entry, &exit, nullptr); }));
}

}

int main() {
    CheckLevel();
    CheckFormat();
    CheckArguments();
    CheckFunctions();
    CheckNames();
    CheckFaults();
    utrace_setLevel_nid_postfix(UTRACE_VERBOSE);
    u_cleanup_nid_postfix();
    Require(utrace_getLevel_nid_postfix() == UTRACE_OFF && Installed().Empty());
    std::puts("ICU trace tests passed");
}
