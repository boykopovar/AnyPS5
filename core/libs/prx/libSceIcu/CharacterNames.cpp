#include "prx/libSceIcu/CharacterNames.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/uchar.h"
#include "uprops.h"
#include "uset_imp.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>

namespace {

struct NameEnumeration {
    Icu::CharacterNameVisitor visitor;
    void* context;
};

UBool U_CALLCONV ForwardName(void* context, UChar32 character, UCharNameChoice choice, const char* name, int32_t length) {
    const auto& enumeration = *static_cast<const NameEnumeration*>(context);
    return enumeration.visitor(enumeration.context, character, choice, name, length) != 0;
}

void U_CALLCONV ForwardAdd(USet* set, UChar32 character) {
    const auto& adder = *reinterpret_cast<const Icu::SetAdder*>(set);
    adder.add(adder.set, character);
}

UCharNameChoice Choice(std::int32_t choice) {
    return static_cast<UCharNameChoice>(choice < 0 ? U_CHAR_NAME_CHOICE_COUNT : choice);
}

constexpr std::int32_t StagedNameCapacity = 256;
constexpr std::size_t SearchedNameLength = 120;
constexpr int OutOfMemory = 12;
constexpr int NameTooLong = 63;

UErrorCode ReadStatus(const std::int32_t* error, const char* caller) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t status = 0;
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) GuestFault_nid_no_patch(caller);
    return static_cast<UErrorCode>(status);
}

void WriteStatus(std::int32_t* error, UErrorCode incoming, UErrorCode status, const char* caller) {
    const auto outgoing = static_cast<std::int32_t>(status);
    if (status != incoming && !GuestCopyOut_nid_no_patch(error, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

std::string CopySearchedName(const char* name, const char* caller) {
    std::string copied;
    const int failure = CopyGuestString_nid_no_patch(name, SearchedNameLength, copied);
    if (failure == NameTooLong) {
        copied.resize(SearchedNameLength);
        if (GuestCopyIn_nid_no_patch(copied.data(), name, copied.size())) return copied;
    }
    if (failure == OutOfMemory) throw std::bad_alloc();
    if (failure != 0) GuestFault_nid_no_patch(caller);
    return copied;
}

}

extern "C" {

std::int32_t APS5_VABI u_charName_nid_postfix(std::int32_t character, std::int32_t choice, char* buffer, std::int32_t capacity,
                                              std::int32_t* error) {
    const auto incoming = ReadStatus(error, __func__);
    auto status = incoming;
    std::array<char, StagedNameCapacity> staged{};
    const auto stagedCapacity = std::min(capacity, StagedNameCapacity);
    const auto result = u_charName(character, Choice(choice), buffer ? staged.data() : nullptr, stagedCapacity, &status);
    if (U_SUCCESS(incoming) && (U_SUCCESS(status) || status == U_BUFFER_OVERFLOW_ERROR) && stagedCapacity > 0 &&
        !GuestCopyOut_nid_no_patch(buffer, staged.data(), static_cast<std::size_t>(std::min(result + 1, stagedCapacity))))
        GuestFault_nid_no_patch(__func__);
    WriteStatus(error, incoming, status, __func__);
    return result;
}

std::int32_t APS5_VABI u_charFromName_nid_postfix(std::int32_t choice, const char* name, std::int32_t* error) {
    const auto incoming = ReadStatus(error, __func__);
    auto status = incoming;
    std::string copied;
    if (U_SUCCESS(incoming) && name && Choice(choice) < U_CHAR_NAME_CHOICE_COUNT) copied = CopySearchedName(name, __func__);
    const auto result = u_charFromName(Choice(choice), copied.c_str(), &status);
    WriteStatus(error, incoming, status, __func__);
    return result;
}

void APS5_VABI u_enumCharNames_nid_postfix(std::int32_t start, std::int32_t limit, Icu::CharacterNameVisitor visitor, void* context,
                                           std::int32_t choice, std::int32_t* error) {
    const auto incoming = ReadStatus(error, __func__);
    NameEnumeration enumeration{visitor, context};
    auto status = incoming;
    u_enumCharNames(start, limit, visitor ? ForwardName : nullptr, &enumeration, Choice(choice), &status);
    WriteStatus(error, incoming, status, __func__);
}

std::int32_t APS5_VABI uprv_getMaxCharNameLength_nid_postfix() {
    return uprv_getMaxCharNameLength();
}

void APS5_VABI uprv_getCharNameCharacters_nid_postfix(const Icu::SetAdder* adder) {
    if (!adder) APS5_INVALID_ARG_EX;
    Icu::SetAdder copied{};
    if (!GuestCopyIn_nid_no_patch(&copied, adder, sizeof(copied))) GuestFault_nid_no_patch(__func__);
    if (!copied.add) APS5_INVALID_ARG_EX;
    USetAdder forward{reinterpret_cast<USet*>(&copied), ForwardAdd, nullptr, nullptr, nullptr, nullptr};
    uprv_getCharNameCharacters(&forward);
}

}
