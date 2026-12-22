// Derived from icu4c/source/common/normalizer2impl.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normalizer2impl.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Normalizer2ImplNorm16.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

namespace {

struct Fields {
    const void* vtable;
    char16_t minDecompNoCP;
    char16_t minCompNoMaybeCP;
    char16_t minLcccCP;
    std::uint16_t minYesNo;
    std::uint16_t minYesNoMappingsOnly;
    std::uint16_t minNoNo;
    std::uint16_t minNoNoCompBoundaryBefore;
    std::uint16_t minNoNoCompNoMaybeCC;
    std::uint16_t minNoNoEmpty;
    std::uint16_t limitNoNo;
    std::uint16_t centerNoNoDelta;
    std::uint16_t minMaybeYes;
    const void* normTrie;
    const std::uint16_t* maybeYesCompositions;
    const std::uint16_t* extraData;
};

static_assert(offsetof(Fields, minDecompNoCP) == 8);
static_assert(offsetof(Fields, minYesNo) == 14);
static_assert(offsetof(Fields, minYesNoMappingsOnly) == 16);
static_assert(offsetof(Fields, minNoNo) == 18);
static_assert(offsetof(Fields, minNoNoCompNoMaybeCC) == 22);
static_assert(offsetof(Fields, limitNoNo) == 26);
static_assert(offsetof(Fields, centerNoNoDelta) == 28);
static_assert(offsetof(Fields, minMaybeYes) == 30);
static_assert(offsetof(Fields, extraData) == 48);
static_assert(sizeof(Fields) == 56);

constexpr std::uint16_t Inert = 1;
constexpr std::uint16_t JamoVT = 0xfe00;
constexpr std::uint16_t HasCompBoundaryAfter = 1;
constexpr unsigned OffsetShift = 1;
constexpr unsigned DeltaShift = 3;
constexpr std::uint16_t DeltaTrailCCMask = 6;
constexpr std::uint16_t DeltaTrailCC1 = 2;
constexpr std::uint16_t TrailCC1Limit = 0x1ff;

Fields Load(const Icu::Normalizer2Impl* impl, const char* function) {
    Fields fields;
    GuestCopyInOrThrow(&fields, impl, sizeof(fields), function);
    return fields;
}

const std::uint16_t* Mapping(const Fields& fields, std::uint16_t norm16) {
    return fields.extraData + (norm16 >> OffsetShift);
}

std::uint16_t FirstUnit(const Fields& fields, std::uint16_t norm16, const char* function) {
    std::uint16_t unit;
    GuestCopyInOrThrow(&unit, Mapping(fields, norm16), sizeof(unit), function);
    return unit;
}

bool TrailCC01(const Fields& fields, std::uint16_t norm16, const char* function) {
    if (norm16 == Inert) return true;
    if (norm16 >= fields.limitNoNo) return (norm16 & DeltaTrailCCMask) <= DeltaTrailCC1;
    return FirstUnit(fields, norm16, function) <= TrailCC1Limit;
}

}

extern "C" {

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return fields.minNoNo <= norm16 && norm16 < fields.minMaybeYes;
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return fields.minMaybeYes <= norm16 && norm16 <= JamoVT;
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18isMaybeOrNonZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return norm16 >= fields.minMaybeYes;
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl11isHangulLVTEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return norm16 == (fields.minYesNoMappingsOnly | HasCompBoundaryAfter);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18isCompYesAndZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return norm16 < fields.minNoNo;
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21isDecompNoAlgorithmicEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return norm16 >= fields.limitNoNo;
}

std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl30getTrailCCFromCompYesAndZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    if (norm16 <= fields.minYesNo) return 0;
    return static_cast<std::uint8_t>(FirstUnit(fields, norm16, __func__) >> 8);
}

std::int32_t APS5_VABI _ZNK6icu_6815Normalizer2Impl19getAlgorithmicDeltaEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return (norm16 >> DeltaShift) - fields.centerNoNoDelta;
}

const std::uint16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl10getMappingEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return Mapping(fields, norm16);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c, std::uint16_t norm16) {
    const Fields fields = Load(impl, __func__);
    return c < fields.minCompNoMaybeCP || norm16 < fields.minNoNoCompNoMaybeCC ||
           (fields.limitNoNo <= norm16 && norm16 < fields.minMaybeYes);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16, std::int8_t onlyContiguous) {
    if ((norm16 & HasCompBoundaryAfter) == 0) return 0;
    return !onlyContiguous || TrailCC01(Load(impl, __func__), norm16, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16) {
    return TrailCC01(Load(impl, __func__), norm16, __func__);
}

}
