#include "prx/libSceIcu/BreakIterator.hpp"
#include "prx/libc/include/General.hpp"
#include "rbbidata.h"
#include "unicode/rbbi.h"
#include "unicode/ubrk.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace {

struct Status {
    std::int32_t* address;
    std::int32_t incoming;
    UErrorCode value;
    const char* caller;

    Status(std::int32_t* guest, const char* function) : address(guest), incoming(0), caller(function) {
        if (!GuestCopyIn_nid_no_patch(&incoming, address, sizeof(incoming))) throw std::invalid_argument(caller);
        value = static_cast<UErrorCode>(incoming);
    }

    void Commit() const {
        const auto result = static_cast<std::int32_t>(value);
        if (result != incoming && !GuestCopyOut_nid_no_patch(address, &result, sizeof(result)))
            throw std::invalid_argument(caller);
    }
};

using icu::RBBIDataHeader;
using icu::RBBIStateTable;

bool Contains(const RBBIDataHeader& header, std::uint32_t offset, std::uint32_t length,
              std::size_t minimum, std::size_t alignment) {
    return offset >= sizeof(header) && offset % alignment == 0 &&
           offset <= header.fLength && length >= minimum && length <= header.fLength - offset;
}

bool ValidStateTable(const std::uint8_t* rules, const RBBIDataHeader& header,
                     std::uint32_t offset, std::uint32_t length, const char* caller) {
    constexpr std::size_t prefix = offsetof(RBBIStateTable, fTableData);
    if (!Contains(header, offset, length, prefix, alignof(RBBIStateTable))) return false;
    RBBIStateTable table{};
    if (!GuestCopyIn_nid_no_patch(&table, rules + offset, prefix)) throw std::invalid_argument(caller);
    const auto elementSize = (table.fFlags & icu::RBBI_8BITS_ROWS) ? sizeof(std::uint8_t) : sizeof(std::uint16_t);
    const std::uint64_t rowSize = (3 + std::uint64_t{header.fCatCount}) * elementSize;
    return table.fRowLen >= rowSize && table.fRowLen % elementSize == 0 && table.fNumStates >= 2 &&
           table.fNumStates <= (length - prefix) / table.fRowLen;
}

UErrorCode CheckRules(const std::uint8_t* rules, std::int32_t length, const char* caller) {
    if (!rules || length < static_cast<std::int32_t>(sizeof(RBBIDataHeader)) ||
        reinterpret_cast<std::uintptr_t>(rules) % alignof(RBBIDataHeader) != 0)
        return U_ILLEGAL_ARGUMENT_ERROR;
    RBBIDataHeader header{};
    if (!GuestCopyIn_nid_no_patch(&header, rules, sizeof(header))) throw std::invalid_argument(caller);
    if (header.fLength > static_cast<std::uint32_t>(length)) return U_ILLEGAL_ARGUMENT_ERROR;
    if (header.fMagic != 0xb1a0 || !icu::RBBIDataWrapper::isDataVersionAcceptable(header.fFormatVersion) ||
        header.fCatCount < 3)
        return U_INVALID_FORMAT_ERROR;
    if (!GuestReadable_nid_no_patch(rules, header.fLength)) throw std::invalid_argument(caller);
    if (!Contains(header, header.fTrie, header.fTrieLen, 1, alignof(std::uint32_t)) ||
        !Contains(header, header.fRuleSource, header.fRuleSourceLen, 1, 1) ||
        !Contains(header, header.fStatusTable, header.fStatusTableLen, sizeof(std::int32_t), alignof(std::int32_t)) ||
        !ValidStateTable(rules, header, header.fFTable, header.fFTableLen, caller) ||
        !ValidStateTable(rules, header, header.fRTable, header.fRTableLen, caller))
        return U_INVALID_FORMAT_ERROR;
    return U_ZERO_ERROR;
}

void CheckText(const char16_t* text, std::int32_t length, const char* caller) {
    if (!text) return;
    if (length >= 0) {
        if (!GuestReadable_nid_no_patch(text, static_cast<std::size_t>(length) * sizeof(*text)))
            throw std::invalid_argument(caller);
        return;
    }
    constexpr std::size_t pageBytes = 4096;
    std::array<char16_t, pageBytes / sizeof(char16_t)> buffer;
    auto address = reinterpret_cast<std::uintptr_t>(text);
    auto remaining = static_cast<std::size_t>(INT32_MAX);
    while (remaining > 0) {
        const auto pageRemaining = (pageBytes - address % pageBytes) / sizeof(char16_t);
        const auto count = std::min(remaining, pageRemaining);
        const auto bytes = count * sizeof(char16_t);
        if (!count || bytes > UINTPTR_MAX - address ||
            !GuestCopyIn_nid_no_patch(buffer.data(), reinterpret_cast<const void*>(address), bytes))
            throw std::invalid_argument(caller);
        if (std::find(buffer.begin(), buffer.begin() + count, char16_t{}) != buffer.begin() + count) return;
        address += bytes;
        remaining -= count;
    }
    throw std::invalid_argument(caller);
}

} // namespace

extern "C" {

UBreakIterator* APS5_VABI ubrk_openBinaryRules_nid_postfix(const std::uint8_t* rules, std::int32_t rulesLength,
                                                        const char16_t* text, std::int32_t textLength,
                                                        std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.value)) return nullptr;
    const auto checked = CheckRules(rules, rulesLength, __func__);
    if (U_FAILURE(checked) || (text && textLength < -1)) {
        status.value = U_FAILURE(checked) ? checked : U_ILLEGAL_ARGUMENT_ERROR;
        status.Commit();
        return nullptr;
    }
    CheckText(text, textLength, __func__);
    std::unique_ptr<UBreakIterator, decltype(&ubrk_close_78)> iterator(
        ubrk_openBinaryRules(rules, rulesLength, text, textLength, &status.value), ubrk_close_78);
    status.Commit();
    return iterator.release();
}

std::int32_t APS5_VABI ubrk_getBinaryRules_nid_postfix(UBreakIterator* iterator, std::uint8_t* rules,
                                                      std::int32_t capacity, std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.value)) return 0;
    auto* breakIterator = reinterpret_cast<icu::BreakIterator*>(iterator);
    if (iterator && !GuestReadable_nid_no_patch(iterator, sizeof(void*))) throw std::invalid_argument(__func__);
    auto* ruleIterator = dynamic_cast<icu::RuleBasedBreakIterator*>(breakIterator);
    if (!ruleIterator || capacity < 0 || (!rules && capacity != 0)) {
        status.value = U_ILLEGAL_ARGUMENT_ERROR;
        status.Commit();
        return 0;
    }
    std::uint32_t size = 0;
    const auto* compiled = ruleIterator->getBinaryRules(size);
    if (size > INT32_MAX) {
        status.value = U_INDEX_OUTOFBOUNDS_ERROR;
        status.Commit();
        return 0;
    }
    const auto result = static_cast<std::int32_t>(size);
    if (rules) {
        if (result > capacity) status.value = U_BUFFER_OVERFLOW_ERROR;
        else if (size != 0 && !GuestCopyOut_nid_no_patch(rules, compiled, size)) throw std::invalid_argument(__func__);
    }
    status.Commit();
    return result;
}

}
