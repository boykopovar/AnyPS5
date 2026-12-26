#pragma once

#include <cstdint>

#include "prx/libc/include/general/VabiMacros.hpp"

namespace Icu {
struct Normalizer2Impl;
struct ReorderingBuffer;
struct UnicodeString;
} // namespace Icu

extern "C" {
void APS5_VABI _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const Icu::Normalizer2Impl* impl, Icu::UnicodeString* dest, std::int32_t* status);
void APS5_VABI _ZN6icu_6816ReorderingBufferC2ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const Icu::Normalizer2Impl* impl, Icu::UnicodeString* dest, std::int32_t* status);
void APS5_VABI _ZN6icu_6816ReorderingBufferD1Ev(Icu::ReorderingBuffer* buffer);
void APS5_VABI _ZN6icu_6816ReorderingBufferD2Ev(Icu::ReorderingBuffer* buffer);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer4initEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t destCapacity, std::int32_t* status);
std::int8_t APS5_VABI _ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
    const Icu::ReorderingBuffer* buffer, const char16_t* start, const char16_t* limit);
std::int8_t APS5_VABI _ZNK6icu_6816ReorderingBuffer6equalsEPKhS2__nid_postfix(
    const Icu::ReorderingBuffer* buffer, const std::uint8_t* otherStart, const std::uint8_t* otherLimit);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer19appendSupplementaryEihR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::uint8_t cc, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const char16_t* s, std::int32_t length, std::int8_t isNfc,
    std::uint8_t leadCC, std::uint8_t trailCC, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer12appendZeroCCEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const char16_t* start, const char16_t* limit, std::int32_t* status);
void APS5_VABI _ZN6icu_6816ReorderingBuffer6removeEv_nid_postfix(Icu::ReorderingBuffer* buffer);
void APS5_VABI _ZN6icu_6816ReorderingBuffer12removeSuffixEi_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t suffixLength);
std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer6resizeEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t appendLength, std::int32_t* status);
void APS5_VABI _ZN6icu_6816ReorderingBuffer12skipPreviousEv_nid_postfix(Icu::ReorderingBuffer* buffer);
std::uint8_t APS5_VABI _ZN6icu_6816ReorderingBuffer10previousCCEv_nid_postfix(Icu::ReorderingBuffer* buffer);
void APS5_VABI _ZN6icu_6816ReorderingBuffer6insertEih_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::uint8_t cc);

Icu::UnicodeString* APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const Icu::UnicodeString* src, Icu::UnicodeString* dest, std::int32_t* status);
void APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_RNS_13UnicodeStringEiR10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, Icu::UnicodeString* dest,
    std::int32_t destLengthEstimate, std::int32_t* status);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    Icu::ReorderingBuffer* buffer, std::int32_t* status);
void APS5_VABI _ZNK6icu_6815Normalizer2Impl18decomposeAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, std::int8_t doDecompose,
    Icu::UnicodeString* safeMiddle, Icu::ReorderingBuffer* buffer, std::int32_t* status);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t stopAtCompBoundary, std::int8_t onlyContiguous, Icu::ReorderingBuffer* buffer, std::int32_t* status);
const std::uint8_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKhS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const std::uint8_t* src, const std::uint8_t* limit,
    std::int8_t stopAtCompBoundary, std::int8_t onlyContiguous, Icu::ReorderingBuffer* buffer, std::int32_t* status);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEitRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, std::int32_t c, std::uint16_t norm16,
    Icu::ReorderingBuffer* buffer, std::int32_t* status);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl7composeEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t onlyContiguous, std::int8_t doCompose, Icu::ReorderingBuffer* buffer, std::int32_t* status);
void APS5_VABI _ZNK6icu_6815Normalizer2Impl16composeAndAppendEPKDsS2_aaRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t doCompose, std::int8_t onlyContiguous, Icu::UnicodeString* safeMiddle,
    Icu::ReorderingBuffer* buffer, std::int32_t* status);
void APS5_VABI _ZNK6icu_6815Normalizer2Impl9recomposeERNS_16ReorderingBufferEia_nid_postfix(
    const Icu::Normalizer2Impl* impl, Icu::ReorderingBuffer* buffer, std::int32_t recomposeStartIndex,
    std::int8_t onlyContiguous);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl7makeFCDEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    Icu::ReorderingBuffer* buffer, std::int32_t* status);
void APS5_VABI _ZNK6icu_6815Normalizer2Impl16makeFCDAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, std::int8_t doMakeFCD,
    Icu::UnicodeString* safeMiddle, Icu::ReorderingBuffer* buffer, std::int32_t* status);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl30copyLowPrefixFromNulTerminatedEPKDsiPNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, std::int32_t minNoMaybeCP,
    Icu::ReorderingBuffer* buffer, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13getCanonValueEi_nid_postfix(
    const Icu::Normalizer2Impl* impl, std::int32_t c);

void APS5_VABI _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status);
void APS5_VABI _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int8_t compat, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status);
void APS5_VABI _ZN6icu_6810Normalizer9decomposeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int8_t compat, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status);
Icu::UnicodeString* APS5_VABI _ZN6icu_6810Normalizer11concatenateERKNS_13UnicodeStringES3_RS1_18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString* left, const Icu::UnicodeString* right, Icu::UnicodeString* result,
    std::int32_t mode, std::int32_t options, std::int32_t* status);
}
