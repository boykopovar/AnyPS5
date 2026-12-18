#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct StringPiece {
    const char* data;
    std::int32_t length;

    StringPiece Substr_nid_no_patch(std::int32_t position, std::int32_t count) const;
};

static_assert(offsetof(StringPiece, length) == 8);
static_assert(sizeof(StringPiece) == 16);

}

extern "C" std::int8_t APS5_VABI _ZN6icu_68eqERKNS_11StringPieceES2__nid_postfix(const Icu::StringPiece* left, const Icu::StringPiece* right);
extern "C" std::int32_t APS5_VABI _ZN6icu_6811StringPiece4findES0_i_nid_postfix(Icu::StringPiece* self, Icu::StringPiece needle,
                                                                                std::int32_t offset);

extern "C" {

void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position, std::int32_t length);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position, std::int32_t length);
std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other);

}
