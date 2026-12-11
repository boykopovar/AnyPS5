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
constexpr std::int32_t ListAnd = 0;
constexpr std::int32_t ListWide = 0;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU formatted value check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string_view(error.what())
                    .starts_with("ufmtval_getString_nid_postfix called with an input the console module faults on"),
                location);
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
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

    ulistfmt_closeResult_nid_postfix(result);
    ulistfmt_close_nid_postfix(formatter);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    CheckListValue(argv[1]);
    return 0;
}
