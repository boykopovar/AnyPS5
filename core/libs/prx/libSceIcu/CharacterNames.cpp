#include "prx/libSceIcu/Identified.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "unicode/uchar.h"
#include <cstdint>

namespace {

constexpr std::int32_t kSentinelCodePoint = 0xFFFF;

bool ValidNameChoice(std::int32_t nameChoice) {
    return nameChoice >= 0 && nameChoice < static_cast<std::int32_t>(U_CHAR_NAME_CHOICE_COUNT);
}

std::int32_t CharName(std::int32_t code, std::int32_t nameChoice,
                      char* buffer, std::int32_t bufferLength,
                      std::int32_t* status) {
    if (Icu::Failure(status)) return 0;
    if (!ValidNameChoice(nameChoice) || bufferLength < 0 || (bufferLength > 0 && !buffer)) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    auto icuStatus = static_cast<UErrorCode>(*status);
    const std::int32_t length = u_charName(
        static_cast<UChar32>(code),
        static_cast<UCharNameChoice>(nameChoice),
        buffer,
        bufferLength,
        &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
    return length;
}

std::int32_t CharFromName(std::int32_t nameChoice, const char* name, std::int32_t* status) {
    if (Icu::Failure(status)) return kSentinelCodePoint;
    if (!ValidNameChoice(nameChoice) || !name) {
        *status = Icu::IllegalArgument;
        return kSentinelCodePoint;
    }

    auto icuStatus = static_cast<UErrorCode>(*status);
    const UChar32 code = u_charFromName(
        static_cast<UCharNameChoice>(nameChoice),
        name,
        &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
    return static_cast<std::int32_t>(code);
}

struct GuestEnumContext {
    GuestEnumCharNamesFn callback;
    void* guestContext;
};

UBool U_CALLCONV EnumCharNamesTrampoline(void* rawContext, UChar32 code, UCharNameChoice nameChoice,
                                         const char* name, int32_t length) {
    const auto* ctx = static_cast<const GuestEnumContext*>(rawContext);
    return ctx->callback(
        ctx->guestContext,
        static_cast<std::int32_t>(code),
        static_cast<std::int32_t>(nameChoice),
        name,
        static_cast<std::int32_t>(length)) != 0 ? 1 : 0;
}

void EnumCharNames(std::int32_t start, std::int32_t limit,
                   GuestEnumCharNamesFn fn, void* context,
                   std::int32_t nameChoice, std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!fn || !ValidNameChoice(nameChoice)) {
        *status = Icu::IllegalArgument;
        return;
    }

    GuestEnumContext guestCtx{fn, context};
    auto icuStatus = static_cast<UErrorCode>(*status);
    u_enumCharNames(
        static_cast<UChar32>(start),
        static_cast<UChar32>(limit),
        &EnumCharNamesTrampoline,
        &guestCtx,
        static_cast<UCharNameChoice>(nameChoice),
        &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
}

}

extern "C" {

std::int32_t APS5_VABI u_charName_nid_postfix(std::int32_t code, std::int32_t nameChoice,
                                              char* buffer, std::int32_t bufferLength,
                                              std::int32_t* status) {
    return CharName(code, nameChoice, buffer, bufferLength, status);
}

std::int32_t APS5_VABI u_charFromName_nid_postfix(std::int32_t nameChoice,
                                                  const char* name,
                                                  std::int32_t* status) {
    return CharFromName(nameChoice, name, status);
}

void APS5_VABI u_enumCharNames_nid_postfix(std::int32_t start, std::int32_t limit,
                                           GuestEnumCharNamesFn fn, void* context,
                                           std::int32_t nameChoice, std::int32_t* status) {
    EnumCharNames(start, limit, fn, context, nameChoice, status);
}

}
