#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>

namespace {

constexpr int GuestNameTooLong = 63;
constexpr int GuestOutOfMemory = 12;

struct TableEntry {
    const void* data;
    std::int64_t offset;
};

static_assert(sizeof(TableEntry) == 16);
static_assert(offsetof(TableEntry, offset) == 8);

constexpr std::uint16_t ClassificationRanges[] = {
    'A', 'Z', 1, 'a', 'z', 1, '0', '9', 1,
    'A', 'Z', 1, 'a', 'z', 1,
    0, 31, 1, 127, 127, 1,
    '0', '9', 1,
    '!', '~', 1,
    'a', 'z', 1,
    ' ', '~', 1,
    '!', '/', 1, ':', '@', 1, '[', '`', 1, '{', '~', 1,
    ' ', ' ', 1, '\t', '\r', 1,
    'A', 'Z', 1,
    '0', '9', 1, 'a', 'f', 1, 'A', 'F', 1,
    ' ', ' ', 1, '\t', '\t', 1,
};

constexpr TableEntry ClassificationTable[] = {
    {ClassificationRanges, 0},
    {"alnum", 0}, {"alpha", 9}, {"cntrl", 15}, {"digit", 21},
    {"graph", 24}, {"lower", 27}, {"print", 30}, {"punct", 33},
    {"space", 45}, {"upper", 51}, {"xdigit", 54}, {"blank", 63},
    {nullptr, 69},
};

constexpr std::uint16_t TranslationRanges[] = {
    'A', 'Z', 'a' - 'A',
    'a', 'z', static_cast<std::uint16_t>('A' - 'a'),
};

constexpr TableEntry TranslationTable[] = {
    {TranslationRanges, 0}, {"tolower", 0}, {"toupper", 3}, {nullptr, 6},
};

template<std::size_t N>
std::uint64_t LookupDescriptor(const TableEntry (&table)[N], const char* property, std::size_t maxBytes) {
    std::string name;
    const int status = CopyGuestString_nid_no_patch(property, maxBytes, name);
    if (status == GuestNameTooLong) return 0;
    if (status == GuestOutOfMemory) throw std::bad_alloc();
    if (status != 0) throw std::invalid_argument("unreadable wide property name");
    for (std::size_t index = 1; index + 1 < N; ++index) {
        if (name == static_cast<const char*>(table[index].data)) return static_cast<std::uint64_t>(index);
    }
    return 0;
}

template<std::size_t N>
const std::uint16_t* FindRangeTriplet(const TableEntry (&table)[N], std::uint64_t descriptor, std::uint32_t character) {
    if (descriptor == 0) return nullptr;
    if (descriptor >= N - 1) throw std::invalid_argument("out-of-range wide character descriptor");
    const auto* ranges = static_cast<const std::uint16_t*>(table[0].data);
    for (auto offset = table[descriptor].offset; offset < table[descriptor + 1].offset; offset += 3) {
        if (character >= static_cast<std::uint32_t>(ranges[offset]) &&
            character <= static_cast<std::uint32_t>(ranges[offset + 1])) {
            return ranges + offset;
        }
    }
    return nullptr;
}

}

extern "C" {

const void* APS5_VABI _Getpwctrtab_nid_postfix() {
    return TranslationTable;
}

const void* APS5_VABI _Getpwctytab_nid_postfix() {
    return ClassificationTable;
}

int APS5_VABI iswctype_nid_disambig1_nid_postfix(std::uint32_t character, std::uint64_t descriptor) {
    const auto* triplet = FindRangeTriplet(ClassificationTable, descriptor, character);
    return triplet != nullptr ? static_cast<int>(triplet[2]) : 0;
}

std::uint32_t APS5_VABI towctrans_nid_disambig1_nid_postfix(std::uint32_t character, std::uint64_t descriptor) {
    const auto* triplet = FindRangeTriplet(TranslationTable, descriptor, character);
    if (triplet == nullptr) return character;
    const auto delta = static_cast<std::int16_t>(triplet[2]);
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(character) + delta);
}

std::uint64_t APS5_VABI wctrans_nid_disambig1_nid_postfix(const char* property) {
    return LookupDescriptor(TranslationTable, property, sizeof("tolower"));
}

std::uint64_t APS5_VABI wctype_nid_disambig1_nid_postfix(const char* property) {
    return LookupDescriptor(ClassificationTable, property, sizeof("xdigit"));
}

}
