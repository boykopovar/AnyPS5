#include "prx/libSceIcu/ConstrainedFieldPosition.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t FallbackWarning = -128;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t LengthSentinel = 0x5a5a5a5a;
constexpr std::int32_t InvalidState = 27;
constexpr std::int32_t ListAnd = 0;
constexpr std::int32_t ListWide = 0;
constexpr std::int32_t ListCategory = 3;
constexpr std::int32_t ListSpanCategory = 0x1003;
constexpr std::int32_t LiteralField = 0;
constexpr std::int32_t ElementField = 1;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU formatted value check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFaultIn(std::string_view function, TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception& error) {
        const std::string_view message(error.what());
        Require(message.starts_with(function) &&
                    message.substr(function.size()).starts_with(" called with an input the console module faults on"),
                location);
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    RequireFaultIn("ufmtval_getString_nid_postfix", action, location);
}

std::vector<char> LoadResource(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open());
    std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(!raw.empty());
    const auto length = static_cast<std::int32_t>(raw.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    ures_swap(swapper, raw.data(), length, raw.data(), &status);
    udata_closeSwapper(swapper);
    Require(U_SUCCESS(status));
    return raw;
}

void RegisterData(const std::string& core) {
    struct Item {
        const char* name;
        const void* data;
    };
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[3];
    };
    static const auto english = LoadResource(core + "/en.res");
    static const auto pool = LoadResource(core + "/pool.res");
    static const auto root = LoadResource(core + "/root.res");
    alignas(16) static const Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        3,
        0,
        {{U_ICUDATA_NAME "/en.res", english.data()},
         {U_ICUDATA_NAME "/pool.res", pool.data()},
         {U_ICUDATA_NAME "/root.res", root.data()}}};
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

void Format(const UListFormatter* formatter, UFormattedList* result, std::initializer_list<const char16_t*> items) {
    const std::vector<const char16_t*> strings(items);
    std::int32_t status = 0;
    ulistfmt_formatStringsToResult_nid_postfix(formatter, strings.data(), nullptr, static_cast<std::int32_t>(strings.size()),
                                               result, &status);
    Require(status == 0);
}

void RequireText(const UFormattedValue* value, std::u16string_view expected) {
    for (const std::int32_t incoming : {0, FallbackWarning, NotTerminated}) {
        std::int32_t status = incoming;
        std::int32_t length = LengthSentinel;
        errno = 23;
        const char16_t* text = ufmtval_getString_nid_postfix(value, &length, &status);
        Require(errno == 23);
        Require(text != nullptr && status == incoming);
        Require(length == static_cast<std::int32_t>(expected.size()));
        Require(std::u16string_view(text, expected.size()) == expected);
        status = incoming;
        Require(ufmtval_getString_nid_postfix(value, nullptr, &status) == text && status == incoming);
    }
}

struct GuardedPage {
    void* base = nullptr;
    std::size_t size = 4096;

    GuardedPage() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
        Require(base != nullptr);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
#endif
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }
};

void CheckRejected(const UFormattedValue* value) {
    for (const std::int32_t incoming : {0, FallbackWarning}) {
        std::int32_t length = LengthSentinel;
        std::array<std::uint32_t, 8> foreign{};
        foreign.fill(0xa5a5a5a5);
        std::int32_t status = incoming;
        Require(ufmtval_getString_nid_postfix(reinterpret_cast<const UFormattedValue*>(foreign.data()), &length, &status) ==
                nullptr);
        Require(status == InvalidFormat && length == LengthSentinel);
        for (const auto word : foreign) Require(word == 0xa5a5a5a5);

        status = incoming;
        Require(ufmtval_getString_nid_postfix(nullptr, &length, &status) == nullptr);
        Require(status == IllegalArgument && length == LengthSentinel);
    }
    for (const std::int32_t incoming : {1, 2, 15}) {
        std::int32_t status = incoming;
        std::int32_t length = LengthSentinel;
        Require(ufmtval_getString_nid_postfix(reinterpret_cast<const UFormattedValue*>(std::uintptr_t{0x10}), &length,
                                              &status) == nullptr);
        Require(status == incoming && length == LengthSentinel);
    }

    std::int32_t status = 0;
    std::int32_t length = LengthSentinel;
    std::array<std::uint32_t, 8> forged{};
    forged.fill(0);
    forged[0] = 0x55465600;
    RequireFault([&] { ufmtval_getString_nid_postfix(reinterpret_cast<const UFormattedValue*>(forged.data()), &length, &status); });
    Require(forged[0] == 0x55465600 && forged[1] == 0);
    RequireFault([&] {
        ufmtval_getString_nid_postfix(reinterpret_cast<const UFormattedValue*>(std::uintptr_t{0x10}), &length, &status);
    });
    const GuardedPage page;
    RequireFault([&] { ufmtval_getString_nid_postfix(value, static_cast<std::int32_t*>(page.base), &status); });
    Require(status == 0 && length == LengthSentinel);
    Require(*static_cast<const std::int32_t*>(page.base) == 0);
}

struct Span {
    std::int32_t category;
    std::int32_t field;
    std::int32_t start;
    std::int32_t limit;
};

void RequirePositions(const UFormattedValue* value, UConstrainedFieldPosition* position, std::initializer_list<Span> expected,
                      std::int32_t end, std::int32_t endCategory, std::int32_t endField,
                      std::source_location location = std::source_location::current()) {
    for (const auto& span : expected) {
        std::int32_t status = FallbackWarning;
        errno = 29;
        Require(ufmtval_nextPosition_nid_postfix(value, position, &status) == 1 && status == FallbackWarning, location);
        Require(errno == 29, location);
        std::int32_t start = -1;
        std::int32_t limit = -1;
        status = 0;
        ucfpos_getIndexes_nid_postfix(position, &start, &limit, &status);
        Require(ucfpos_getCategory_nid_postfix(position, &status) == span.category, location);
        Require(ucfpos_getField_nid_postfix(position, &status) == span.field, location);
        Require(start == span.start && limit == span.limit && status == 0, location);
    }
    std::int32_t status = 0;
    Require(ufmtval_nextPosition_nid_postfix(value, position, &status) == 0 && status == 0, location);
    std::int32_t start = -1;
    std::int32_t limit = -1;
    ucfpos_getIndexes_nid_postfix(position, &start, &limit, &status);
    Require(start == end && limit == end, location);
    Require(ucfpos_getCategory_nid_postfix(position, &status) == endCategory, location);
    Require(ucfpos_getField_nid_postfix(position, &status) == endField && status == 0, location);
    Require(ufmtval_nextPosition_nid_postfix(value, position, &status) == 0 && status == 0, location);
}

UConstrainedFieldPosition* OpenPosition() {
    std::int32_t status = 0;
    UConstrainedFieldPosition* position = ucfpos_open_nid_postfix(&status);
    Require(position != nullptr && status == 0);
    return position;
}

void CheckPositions(const UListFormatter* formatter, UFormattedList* result, const UFormattedValue* value) {
    UConstrainedFieldPosition* position = OpenPosition();
    Format(formatter, result, {u"a", u"b", u"c"});
    RequirePositions(value, position,
                     {{ListSpanCategory, 0, 0, 1}, {ListCategory, ElementField, 0, 1}, {ListCategory, LiteralField, 1, 3},
                      {ListSpanCategory, 1, 3, 4}, {ListCategory, ElementField, 3, 4}, {ListCategory, LiteralField, 4, 10},
                      {ListSpanCategory, 2, 10, 11}, {ListCategory, ElementField, 10, 11}},
                     11, ListCategory, ElementField);
    ucfpos_close_nid_postfix(position);

    position = OpenPosition();
    std::int32_t status = 0;
    ucfpos_constrainCategory_nid_postfix(position, ListCategory, &status);
    RequirePositions(value, position,
                     {{ListCategory, ElementField, 0, 1}, {ListCategory, LiteralField, 1, 3}, {ListCategory, ElementField, 3, 4},
                      {ListCategory, LiteralField, 4, 10}, {ListCategory, ElementField, 10, 11}},
                     11, ListCategory, ElementField);
    ucfpos_close_nid_postfix(position);

    position = OpenPosition();
    ucfpos_constrainField_nid_postfix(position, ListSpanCategory, 1, &status);
    RequirePositions(value, position, {{ListSpanCategory, 1, 3, 4}}, 11, ListSpanCategory, 1);
    ucfpos_close_nid_postfix(position);

    position = OpenPosition();
    ucfpos_constrainField_nid_postfix(position, ListCategory, ElementField, &status);
    Format(formatter, result, {u"xy", u"z"});
    RequirePositions(value, position, {{ListCategory, ElementField, 0, 2}, {ListCategory, ElementField, 7, 8}}, 8, ListCategory,
                     ElementField);

    std::array<std::uint32_t, 8> foreign{};
    foreign.fill(0xa5a5a5a5);
    auto* foreignPosition = reinterpret_cast<UConstrainedFieldPosition*>(foreign.data());
    for (const std::int32_t incoming : {0, FallbackWarning}) {
        status = incoming;
        Require(ufmtval_nextPosition_nid_postfix(value, foreignPosition, &status) == 0 && status == InvalidFormat);
        status = incoming;
        Require(ufmtval_nextPosition_nid_postfix(value, nullptr, &status) == 0 && status == IllegalArgument);
        status = incoming;
        Require(ufmtval_nextPosition_nid_postfix(reinterpret_cast<const UFormattedValue*>(foreign.data()), nullptr, &status) == 0);
        Require(status == InvalidFormat);
        status = incoming;
        Require(ufmtval_nextPosition_nid_postfix(nullptr, foreignPosition, &status) == 0 && status == IllegalArgument);
    }
    for (const auto word : foreign) Require(word == 0xa5a5a5a5);
    status = 1;
    Require(ufmtval_nextPosition_nid_postfix(reinterpret_cast<const UFormattedValue*>(std::uintptr_t{0x10}),
                                             reinterpret_cast<UConstrainedFieldPosition*>(std::uintptr_t{0x10}), &status) == 0);
    Require(status == 1);

    std::array<std::uint32_t, 8> forged{};
    forged[0] = 0x55465600;
    status = 0;
    RequireFaultIn("ufmtval_nextPosition_nid_postfix", [&] {
        ufmtval_nextPosition_nid_postfix(reinterpret_cast<const UFormattedValue*>(forged.data()), position, &status);
    });
    RequireFaultIn("ufmtval_nextPosition_nid_postfix", [&] {
        ufmtval_nextPosition_nid_postfix(reinterpret_cast<const UFormattedValue*>(std::uintptr_t{0x10}), position, &status);
    });
    RequireFaultIn("ufmtval_nextPosition_nid_postfix", [&] {
        ufmtval_nextPosition_nid_postfix(value, reinterpret_cast<UConstrainedFieldPosition*>(std::uintptr_t{0x10}), &status);
    });
    Require(status == 0);
    ucfpos_close_nid_postfix(position);

    UFormattedList* empty = ulistfmt_openResult_nid_postfix(&status);
    Require(empty != nullptr && status == 0);
    const UFormattedValue* emptyValue = ulistfmt_resultAsValue_nid_postfix(empty, &status);
    Require(emptyValue != nullptr && status == 0);
    position = OpenPosition();
    Require(ufmtval_nextPosition_nid_postfix(emptyValue, position, &status) == 0 && status == InvalidState);
    std::int32_t start = -1;
    std::int32_t limit = -1;
    status = 0;
    ucfpos_getIndexes_nid_postfix(position, &start, &limit, &status);
    Require(start == 0 && limit == 0 && status == 0);
    const GuardedPage page;
    RequireFaultIn("ufmtval_nextPosition_nid_postfix", [&] {
        ufmtval_nextPosition_nid_postfix(emptyValue, position, static_cast<std::int32_t*>(page.base));
    });
    Require(*static_cast<const std::int32_t*>(page.base) == 0);
    ucfpos_close_nid_postfix(position);
    ulistfmt_closeResult_nid_postfix(empty);
}

void CheckListValue(const char* core) {
    RegisterData(core);
    std::int32_t status = 0;
    UListFormatter* formatter = ulistfmt_openForType_nid_postfix("en", ListAnd, ListWide, &status);
    Require(formatter != nullptr && status == 0);
    UFormattedList* result = ulistfmt_openResult_nid_postfix(&status);
    Require(result != nullptr && status == 0);
    const UFormattedValue* value = ulistfmt_resultAsValue_nid_postfix(result, &status);
    Require(value != nullptr && status == 0);

    Format(formatter, result, {u"a", u"b", u"c"});
    RequireText(value, u"a, b, and c");
    Format(formatter, result, {u"x", u"y"});
    RequireText(value, u"x and y");
    CheckRejected(value);
    CheckPositions(formatter, result, value);

    ulistfmt_closeResult_nid_postfix(result);
    ulistfmt_close_nid_postfix(formatter);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    CheckListValue(argv[1]);
    return 0;
}
