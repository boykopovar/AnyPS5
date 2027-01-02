#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

constexpr std::size_t FilteredBreakIteratorBuilderSize = 8;
constexpr std::size_t SimpleFilteredBreakIteratorBuilderSize = 48;

}

extern "C" {

void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderC2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD2Ev_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(std::int32_t* status);
void* APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilder14createInstanceER10UErrorCode_nid_postfix(std::int32_t* status);

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status);
void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status);
void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD2Ev_nid_postfix(void* self);
std::int8_t APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilder18suppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    void* self, const void* string, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilder20unsuppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    void* self, const void* string, std::int32_t* status);

}
