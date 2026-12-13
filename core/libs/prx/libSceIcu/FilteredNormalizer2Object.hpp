#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct LocaleByteSink;
struct Normalizer2;
} // namespace Icu

extern "C" {
void APS5_VABI _ZN6icu_6819FilteredNormalizer2D2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6819FilteredNormalizer2D1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6819FilteredNormalizer2D0Ev_nid_postfix(void* self);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t codePoint, void* decomposition);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t codePoint, void* decomposition);
void* APS5_VABI _ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const void* source, void* destination, std::int32_t* error);
void* APS5_VABI _ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_17USetSpanConditionR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const void* source, void* destination, std::int32_t spanCondition,
    std::int32_t* error);
void* APS5_VABI _ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int32_t* error);
void* APS5_VABI _ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_aR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int8_t doNormalize, std::int32_t* error);
void* APS5_VABI _ZNK6icu_6819FilteredNormalizer26appendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int32_t* error);
void APS5_VABI _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t options, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error);
void APS5_VABI _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjPKciRNS_8ByteSinkEPNS_5EditsE17USetSpanConditionR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t options, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t spanCondition, std::int32_t* error);
}
