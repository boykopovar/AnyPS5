#include "prx/libSceIcu/CharacterNames.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/uchar.h"
#include "uprops.h"
#include "uset_imp.h"
#include <cstdint>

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

UErrorCode LoadStatus(std::int32_t* error, const char* function) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t raw = 0;
    if (!GuestCopyIn_nid_no_patch(&raw, error, sizeof(raw))) GuestFault_nid_no_patch(function);
    return static_cast<UErrorCode>(raw);
}

void StoreStatus(std::int32_t* error, UErrorCode status, const char* function) {
    const auto raw = static_cast<std::int32_t>(status);
    if (!GuestCopyOut_nid_no_patch(error, &raw, sizeof(raw))) GuestFault_nid_no_patch(function);
}

}

extern "C" {

std::int32_t APS5_VABI u_charName_nid_postfix(std::int32_t character, std::int32_t choice, char* buffer, std::int32_t capacity,
                                              std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    auto result = u_charName(character, Choice(choice), buffer, capacity, &status);
    StoreStatus(error, status, __func__);
    return result;
}

std::int32_t APS5_VABI u_charFromName_nid_postfix(std::int32_t choice, const char* name, std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    auto result = u_charFromName(Choice(choice), name, &status);
    StoreStatus(error, status, __func__);
    return result;
}

void APS5_VABI u_enumCharNames_nid_postfix(std::int32_t start, std::int32_t limit, Icu::CharacterNameVisitor visitor, void* context,
                                           std::int32_t choice, std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    NameEnumeration enumeration{visitor, context};
    u_enumCharNames(start, limit, visitor ? ForwardName : nullptr, &enumeration, Choice(choice), &status);
    StoreStatus(error, status, __func__);
}

std::int32_t APS5_VABI uprv_getMaxCharNameLength_nid_postfix() {
    return uprv_getMaxCharNameLength();
}

void APS5_VABI uprv_getCharNameCharacters_nid_postfix(const Icu::SetAdder* adder) {
    if (!adder) APS5_INVALID_ARG_EX;
    Icu::SetAdder local{};
    if (!GuestCopyIn_nid_no_patch(&local, adder, sizeof(local))) GuestFault_nid_no_patch(__func__);
    if (!local.add) APS5_INVALID_ARG_EX;
    USetAdder forward{reinterpret_cast<USet*>(&local), ForwardAdd, nullptr, nullptr, nullptr, nullptr};
    uprv_getCharNameCharacters(&forward);
}

}
