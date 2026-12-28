#pragma once

#include "prx/libSceIcu/include/StringPiece.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI _ZN6icu_6811StringPieceC1Ev_nid_postfix(Icu::StringPiece* self);
void APS5_VABI _ZN6icu_6811StringPieceC2Ev_nid_postfix(Icu::StringPiece* self);
void APS5_VABI _ZN6icu_6811StringPieceC1EPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length);
void APS5_VABI _ZN6icu_6811StringPieceC2EPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length);
void APS5_VABI _ZN6icu_6811StringPieceC1EDn_nid_postfix(Icu::StringPiece* self, std::nullptr_t data);
void APS5_VABI _ZN6icu_6811StringPieceC2EDn_nid_postfix(Icu::StringPiece* self, std::nullptr_t data);
void APS5_VABI _ZN6icu_6811StringPiece5clearEv_nid_postfix(Icu::StringPiece* self);
const char* APS5_VABI _ZNK6icu_6811StringPiece4dataEv_nid_postfix(const Icu::StringPiece* self);
std::int32_t APS5_VABI _ZNK6icu_6811StringPiece6lengthEv_nid_postfix(const Icu::StringPiece* self);
std::int32_t APS5_VABI _ZNK6icu_6811StringPiece4sizeEv_nid_postfix(const Icu::StringPiece* self);
void APS5_VABI _ZN6icu_6811StringPiece13remove_prefixEi_nid_postfix(Icu::StringPiece* self, std::int32_t count);
void APS5_VABI _ZN6icu_6811StringPiece3setEPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length);
Icu::StringPiece APS5_VABI _ZNK6icu_6811StringPiece6substrEii_nid_postfix(const Icu::StringPiece* self, std::int32_t position, std::int32_t length);
void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position, std::int32_t length);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position, std::int32_t length);
std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other);

}
