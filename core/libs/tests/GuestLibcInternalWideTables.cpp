#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include "GuardedBuffer.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#include <type_traits>

namespace {

using Getter = const void* (APS5_VABI*)();
static_assert(std::is_same_v<decltype(&_Getpwctytab_nid_postfix), Getter>);
static_assert(std::is_same_v<decltype(&_Getpwctrtab_nid_postfix), Getter>);

struct TableEntry {
    const void* data;
    std::int64_t offset;
};

static_assert(sizeof(TableEntry) == 16);
static_assert(offsetof(TableEntry, offset) == 8);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "wide tables: %s\n", message);
    std::abort();
}

template<typename Fn>
void RequireThrowsInvalidArgument(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, message);
}

using Lookup = std::uint64_t (APS5_VABI *)(const char*);
static_assert(std::is_same_v<decltype(&wctype_nid_disambig1_nid_postfix), Lookup>);
static_assert(std::is_same_v<decltype(&wctrans_nid_disambig1_nid_postfix), Lookup>);
static_assert(std::is_same_v<decltype(&iswctype_nid_disambig1_nid_postfix), int (APS5_VABI *)(std::uint32_t, std::uint64_t)>);
static_assert(std::is_same_v<decltype(&towctrans_nid_disambig1_nid_postfix), std::uint32_t (APS5_VABI *)(std::uint32_t, std::uint64_t)>);

void CheckPropertyLookup(Lookup lookup, const char* token, std::uint64_t descriptor, const char* unknown) {
    RequireThrowsInvalidArgument([&] { static_cast<void>(lookup(nullptr)); }, "null property name throws");
    Require(lookup("") == 0 && lookup(unknown) == 0, "unrecognized property names have no descriptor");

    GuardedBuffer pages;
    const std::size_t bytes = std::strlen(token) + 1;
    auto* tooLong = pages.At<char>(bytes + 1);
    std::memcpy(tooLong, token, bytes - 1);
    tooLong[bytes - 1] = '!';
    tooLong[bytes] = '\0';
    Require(lookup(tooLong) == 0, "over-length readable property names have no descriptor");

    auto* name = pages.At<char>(bytes);
    std::memcpy(name, token, bytes);
    Require(lookup(name) == descriptor, "the longest valid property is accepted at a page boundary");
    name[bytes - 1] = '!';
    Require(lookup(name) == 0, "an unterminated property reaching the byte bound is rejected");
    RequireThrowsInvalidArgument([&] { static_cast<void>(lookup(name + 1)); },
                                 "an incomplete shorter suffix at page end throws");
}

template<std::size_t N>
std::array<TableEntry, N> ReadTable(Getter getter, const std::array<const char*, N>& names,
                                  const std::array<std::int64_t, N>& offsets) {
    errno = 71;
    const void* address = getter();
    Require(errno == 71, "getter preserves errno");
    Require(address != nullptr, "getter returns a table");
    Require(getter() == address, "table identity is stable");
    const void* otherAddress = nullptr;
    int otherErrno = 0;
    std::thread other([&] {
        errno = 86;
        otherAddress = getter();
        otherErrno = errno;
    });
    other.join();
    Require(otherAddress == address && otherErrno == 86, "table is shared and preserves another thread's errno");
    std::array<TableEntry, N> table{};
    std::memcpy(table.data(), address, sizeof(table));
    Require(table[0].data != nullptr, "range data is present");
    for (std::size_t i = 0; i < N; ++i) {
        Require(table[i].offset == offsets[i], "range offsets match the guest layout");
        if (i == 0) continue;
        if (names[i] == nullptr) Require(table[i].data == nullptr, "table ends with a null name");
        else Require(table[i].data != nullptr && std::strcmp(static_cast<const char*>(table[i].data), names[i]) == 0,
                     "property names and order match the guest layout");
    }
    return table;
}

int Classify(const TableEntry* table, std::size_t property, std::uint32_t character) {
    const auto* ranges = static_cast<const std::uint16_t*>(table[0].data);
    for (auto i = table[property].offset; i < table[property + 1].offset; i += 3) {
        if (character >= ranges[i] && character <= ranges[i + 1]) return ranges[i + 2];
    }
    return 0;
}

std::uint32_t Transform(const TableEntry* table, std::size_t property, std::uint32_t character) {
    const auto* ranges = static_cast<const std::uint16_t*>(table[0].data);
    for (auto i = table[property].offset; i < table[property + 1].offset; i += 3) {
        if (character >= ranges[i] && character <= ranges[i + 1])
            return static_cast<std::uint16_t>(character + ranges[i + 2]);
    }
    return character;
}

void CheckClassification() {
    const auto table = ReadTable<14>(_Getpwctytab_nid_postfix,
        {nullptr, "alnum", "alpha", "cntrl", "digit", "graph", "lower", "print", "punct", "space", "upper", "xdigit", "blank", nullptr},
        {0, 0, 9, 15, 21, 24, 27, 30, 33, 45, 51, 54, 63, 69});
    std::array<std::uint16_t, 69> original{};
    std::memcpy(original.data(), table[0].data, sizeof(original));
    CheckPropertyLookup(wctype_nid_disambig1_nid_postfix, "xdigit", 11, "ALPHA");
    std::array<std::uint64_t, 12> descriptors{};
    for (std::size_t i = 0; i < descriptors.size(); ++i) {
        const auto* name = static_cast<const char*>(table[i + 1].data);
        descriptors[i] = wctype_nid_disambig1_nid_postfix(name);
        Require(descriptors[i] == i + 1, "wctype returns the enumerated class descriptor");
    }
    const auto alphaMask = wctype_nid_postfix("alpha");
    Require(alphaMask != descriptors[1] && alphaMask >= 13 && iswctype_nid_postfix('A', alphaMask) != 0,
            "bundled libc uses a foreign out-of-range class mask");
    RequireThrowsInvalidArgument([&] { static_cast<void>(iswctype_nid_disambig1_nid_postfix('A', alphaMask)); },
                                 "foreign libc class mask throws");
    Require(wctype_nid_postfix("rune") != 0 && wctype_nid_disambig1_nid_postfix("rune") == 0,
            "the legacy table excludes FreeBSD-only properties");
    Require(iswctype_nid_disambig1_nid_postfix('A', 0) == 0 &&
            iswctype_nid_disambig1_nid_postfix(0x10000u, 0) == 0,
            "zero descriptor does not classify characters");
    RequireThrowsInvalidArgument([] { static_cast<void>(iswctype_nid_disambig1_nid_postfix('A', 13)); },
                                 "first invalid nonzero classification descriptor throws");
    RequireThrowsInvalidArgument([] { static_cast<void>(iswctype_nid_disambig1_nid_postfix('A', 0x100000002ull)); },
                                 "huge classification descriptor throws");
    RequireThrowsInvalidArgument([] {
        static_cast<void>(iswctype_nid_disambig1_nid_postfix('A', std::numeric_limits<std::uint64_t>::max()));
    }, "maximum classification descriptor throws");

    for (std::uint32_t c = 0; c <= 0xffff; ++c) {
        const bool upper = c >= 'A' && c <= 'Z';
        const bool lower = c >= 'a' && c <= 'z';
        const bool digit = c >= '0' && c <= '9';
        const bool graph = c >= '!' && c <= '~';
        const std::array<bool, 12> expected = {
            upper || lower || digit, upper || lower, c < 32 || c == 127, digit, graph, lower,
            c >= ' ' && c <= '~', graph && !upper && !lower && !digit, c == ' ' || (c >= '\t' && c <= '\r'),
            upper, digit || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'), c == ' ' || c == '\t',
        };
        for (std::size_t i = 0; i < expected.size(); ++i) {
            Require(Classify(table.data(), i + 1, c) == static_cast<int>(expected[i]), "classification matches C-locale rules across the BMP");
            Require(iswctype_nid_disambig1_nid_postfix(c, descriptors[i]) == static_cast<int>(expected[i]),
                    "iswctype matches C-locale rules across the BMP");
        }
    }
    for (auto c : {0x10000u, 0x10041u, 0x10ffffu, 0x110000u, 0x80000000u, std::numeric_limits<std::uint32_t>::max()}) {
        for (auto descriptor : descriptors) {
            Require(Classify(table.data(), descriptor, c) == 0, "out-of-range values are unclassified");
            Require(iswctype_nid_disambig1_nid_postfix(c, descriptor) == 0, "iswctype does not truncate wide characters");
        }
    }
    Require(std::memcmp(original.data(), table[0].data, sizeof(original)) == 0, "classification range data is unchanged");
    Require(std::memcmp(table.data(), _Getpwctytab_nid_postfix(), sizeof(table)) == 0, "classification table is unchanged");
    std::puts("wide tables: all 12 classes match across 65536 code units and out-of-range values");
}

void CheckTranslation() {
    const auto table = ReadTable<4>(_Getpwctrtab_nid_postfix,
        {nullptr, "tolower", "toupper", nullptr}, {0, 0, 3, 6});
    std::array<std::uint16_t, 6> original{};
    std::memcpy(original.data(), table[0].data, sizeof(original));
    CheckPropertyLookup(wctrans_nid_disambig1_nid_postfix, "tolower", 1, "TOLOWER");
    const auto lowerDescriptor = wctrans_nid_disambig1_nid_postfix("tolower");
    const auto upperDescriptor = wctrans_nid_disambig1_nid_postfix("toupper");
    Require(lowerDescriptor == 1 && upperDescriptor == 2, "wctrans returns the measured case descriptors");
    Require(towctrans_nid_disambig1_nid_postfix('A', 0) == 'A' &&
            towctrans_nid_disambig1_nid_postfix('a', 0) == 'a' &&
            towctrans_nid_disambig1_nid_postfix(0x10041u, 0) == 0x10041u,
            "zero descriptor leaves characters unchanged");
    const auto foreignMask = wctype_nid_postfix("alpha");
    Require(foreignMask >= 3, "bundled libc class mask is outside the translation table");
    RequireThrowsInvalidArgument([&] { static_cast<void>(towctrans_nid_disambig1_nid_postfix('a', foreignMask)); },
                                 "foreign libc mask throws in towctrans");
    RequireThrowsInvalidArgument([] { static_cast<void>(towctrans_nid_disambig1_nid_postfix('a', 3)); },
                                 "first invalid nonzero translation descriptor throws");
    RequireThrowsInvalidArgument([] { static_cast<void>(towctrans_nid_disambig1_nid_postfix('a', 0x100000002ull)); },
                                 "huge translation descriptor throws");
    RequireThrowsInvalidArgument([] {
        static_cast<void>(towctrans_nid_disambig1_nid_postfix('a', std::numeric_limits<std::uint64_t>::max()));
    }, "maximum translation descriptor throws");

    for (std::uint32_t c = 0; c <= 0xffff; ++c) {
        const auto lower = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
        const auto upper = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
        Require(Transform(table.data(), 1, c) == lower, "lowercase conversion matches across the BMP");
        Require(Transform(table.data(), 2, c) == upper, "uppercase conversion matches across the BMP");
        Require(towctrans_nid_disambig1_nid_postfix(c, lowerDescriptor) == lower, "towctrans lowercase matches across the BMP");
        Require(towctrans_nid_disambig1_nid_postfix(c, upperDescriptor) == upper, "towctrans uppercase matches across the BMP");
    }
    for (auto c : {0x10000u, 0x10041u, 0x10061u, 0x10ffffu, 0x110000u, 0x80000000u, std::numeric_limits<std::uint32_t>::max()}) {
        Require(Transform(table.data(), 1, c) == c, "lowercase conversion leaves out-of-range values unchanged");
        Require(Transform(table.data(), 2, c) == c, "uppercase conversion leaves out-of-range values unchanged");
        Require(towctrans_nid_disambig1_nid_postfix(c, lowerDescriptor) == c &&
                towctrans_nid_disambig1_nid_postfix(c, upperDescriptor) == c, "towctrans does not truncate wide characters");
    }
    Require(std::memcmp(original.data(), table[0].data, sizeof(original)) == 0, "translation range data is unchanged");
    Require(std::memcmp(table.data(), _Getpwctrtab_nid_postfix(), sizeof(table)) == 0, "translation table is unchanged");
    std::puts("wide tables: both transforms match across 65536 code units and out-of-range values");
}

}

int main(int argc, char** argv) {
    Require(argc == 2, "select classification or translation");
    if (std::strcmp(argv[1], "classification") == 0) CheckClassification();
    else if (std::strcmp(argv[1], "translation") == 0) CheckTranslation();
    else Require(false, "unknown test selection");
}
