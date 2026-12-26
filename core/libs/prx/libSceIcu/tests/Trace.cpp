#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/utrace.h"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, const char* reason) {
    if (condition) return;
    std::fprintf(stderr, "trace: %s\n", reason);
    std::abort();
}

template<class Call>
void Rejects(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return;
    }
    Require(false, "expected refusal");
}

template<class... Args>
void Compare(const char* format, Args... args) {
    for (int indent : {-1, 0, 3}) {
        const auto size = utrace_format(nullptr, 0, indent, format, args...);
        Require(utrace_format_nid_postfix(nullptr, 0, indent, format, args...) == size, "preflight");
        for (auto capacity : {0, 1, 2, 7, size - 1, size, size + 8}) {
            std::array<char, 512> actual, expected;
            Require(capacity >= 0 && capacity < 510, "test buffer");
            actual.fill('!');
            expected.fill('!');
            const auto need = utrace_format(expected.data() + 1, capacity, indent, format, args...);
            const auto got = utrace_format_nid_postfix(actual.data() + 1, capacity, indent, format, args...);
            if (need != got || actual != expected)
                std::fprintf(stderr, "%s indent %d capacity %d actual %d expected %d\n", format, indent, capacity, got, need);
            Require(need == got && actual == expected, "format bytes, length and sentinels");
        }
    }
}

std::string Last;
int Context = 0;
int Entries = 0;
int Exits = 0;

void APS5_VABI Entry(const void* context, std::int32_t number) {
    Require(context == &Context && number == 12, "entry");
    ++Entries;
    utrace_setLevel_nid_postfix(UTRACE_WARNING);
}

void APS5_VABI Exit(const void* context, std::int32_t number, const char* format, VaList* args) {
    Require(context == &Context && number == 12, "exit");
    std::array<char, 128> buffer{};
    const auto count = utrace_vformat_nid_postfix(buffer.data(), buffer.size(), 0, format, args);
    Last = buffer.data();
    Require(count == static_cast<int>(Last.size()) + 1, "callback length");
    ++Exits;
}

void APS5_VABI Data(const void* context, std::int32_t number, std::int32_t level, const char* format, VaList* args) {
    Require(context == &Context && number == 12 && level == UTRACE_VERBOSE, "data");
    char output[128]{};
    utrace_vformat_nid_postfix(output, sizeof(output), 0, format, args);
    Last = output;
    utrace_setFunctions_nid_postfix(nullptr, nullptr, nullptr, nullptr);
}

void State() {
    Require(utrace_getLevel_nid_postfix() == UTRACE_ERROR, "initial level");
    for (int level : {-20, -1, 0, 1, 2, 4, 7, 9, 20}) {
        utrace_setLevel(level);
        utrace_setLevel_nid_postfix(level);
        Require(utrace_getLevel() == utrace_getLevel_nid_postfix(), "clamped level");
    }
    for (int number : {-1, 0, 1, 8, 0x1000, 0x1001, 0x2001, 0x3000, 0x7777})
        Require(std::strcmp(utrace_functionName(number), utrace_functionName_nid_postfix(number)) == 0, "name");
    utrace_entry_nid_postfix(12);
    utrace_exit_nid_postfix(12, 0);
    Require(Entries == 0 && Exits == 0, "no handlers");
    utrace_setFunctions_nid_postfix(&Context, Entry, Exit, Data);
    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
    utrace_getFunctions_nid_postfix(&context, &entry, &exit, &data);
    Require(context == &Context && entry == Entry && exit == Exit && data == Data, "callback identity");
    utrace_entry_nid_postfix(12);
    Require(Entries == 1 && utrace_getLevel_nid_postfix() == UTRACE_WARNING, "reentrant level change");
    utrace_exit_nid_postfix(12, 0);
    Require(Last == "Returns.", "void");
    utrace_exit_nid_postfix(12, 1, -3);
    Require(Last == "Returns fffffffd.", "integer");
    utrace_exit_nid_postfix(12, 16, 5);
    Require(Last == "Returns.  Status = 00000005.", "status");
    utrace_exit_nid_postfix(12, 17, -2, 7);
    Require(Last == "Returns fffffffe.  Status = 00000007.", "integer and status");
    utrace_exit_nid_postfix(12, 18, 5, &Context);
    char expected[128]{};
    utrace_format(expected, sizeof(expected), 0, "Returns %d.  Status = %p.", 5, &Context);
    Require(Last == expected && Exits == 5, "pointer format");
    Rejects([] { utrace_exit_nid_postfix(12, 4); });
    utrace_data_nid_postfix(12, UTRACE_VERBOSE, "%b %h %d %l %s", 1, 2, 3, std::int64_t{-1}, "stack");
    Require(Last == "01 0002 00000003 ffffffffffffffff stack", "register and stack arguments");
    utrace_entry_nid_postfix(12);
    Require(Entries == 1, "reentrant unregistration");
    utrace_setFunctions_nid_postfix(&Context, Entry, Exit, Data);
    u_cleanup_nid_postfix();
    utrace_getFunctions_nid_postfix(&context, &entry, &exit, &data);
    Require(!context && !entry && !exit && !data && utrace_getLevel_nid_postfix() == UTRACE_OFF, "cleanup");
    Rejects([&] { utrace_getFunctions_nid_postfix(nullptr, &entry, &exit, &data); });
}

void Formats() {
    Compare("");
    Compare("a\nb\n\nc%% %? end%");
    Compare("%b%h %d %l %c %p %s", -2, 0x1234, 0x345, std::int64_t{-100}, '!', &Context, "example");
    Compare("abc\n%s\n%S", "de\nf", u"\u00e6\U00010400", -1);
    Compare("%s %S %S", static_cast<char*>(nullptr), static_cast<char16_t*>(nullptr), 1, u"a\0b", 3);
    const std::int8_t bytes[]{-1, 6, 0};
    const std::int16_t shorts[]{-2, 0x123, 0};
    const std::int32_t ints[]{-3, 0x456, 0};
    const std::int64_t longs[]{-4, 0x789, 0};
    const void* pointers[]{&Context, nullptr};
    const char* strings[]{"hello", "", nullptr};
    const char16_t* wide[]{u"\u20ac", u"ab", nullptr};
    Compare("%vb %vh %vd %vl", bytes, -1, shorts, 2, ints, 0, longs, 3);
    Compare("%vc %vp", "abc", -1, pointers, -1);
    Compare("%vs %vS", strings, -1, wide, 2);
    Compare("%vb", static_cast<const void*>(nullptr), -1);
    Compare("A%cZ", 0);
    Compare("%c", 0);
    Compare("abc\n%c\nxyz", 0);
    char pending[] = "keep";
    const auto* invalid = reinterpret_cast<const char*>(std::uintptr_t{1});
    Rejects([&] { utrace_format_nid_postfix(pending, 5, 0, "abc%s", invalid); });
    Require(std::strcmp(pending, "keep") == 0, "no partial output on unreadable input");

    GuardedBuffer page;
    auto* out = page.At<char>(3);
    Require(utrace_format_nid_postfix(out, 3, 0, "%b", 65) == 3 && std::strcmp(out, "41") == 0,
            "exact capacity at page end");
    Require(utrace_format_nid_postfix(out, INT32_MAX, 0, "%b", 65) == 3 && std::strcmp(out, "41") == 0,
            "write only the formatted prefix at a large capacity");
    page.ReadOnly();
    Require(utrace_format_nid_postfix(nullptr, 0, 0, out) == 3, "read-only format");
    Rejects([&] { utrace_format_nid_postfix(out, 3, 0, "x"); });
    page.NoAccess();
    Require(utrace_format_nid_postfix(out, 0, 0, "%d", 3) == 9, "no output access on preflight");
    Rejects([&] { utrace_format_nid_postfix(nullptr, 0, 0, "%vd", out, 1); });
    const auto* bad = reinterpret_cast<const char*>(std::uintptr_t{1});
    Rejects([&] { utrace_format_nid_postfix(nullptr, 0, 0, bad); });
    Rejects([&] { utrace_format_nid_postfix(nullptr, 0, 0, "%s", bad); });
    Rejects([&] { utrace_vformat_nid_postfix(nullptr, 0, 0, "%b", nullptr); });
    Rejects([&] { utrace_format_nid_postfix(nullptr, 1, 0, "a"); });
}

} // namespace

int main() {
    State();
    Formats();
}
