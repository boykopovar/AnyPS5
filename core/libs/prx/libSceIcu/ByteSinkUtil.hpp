#pragma once
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    std::int32_t, const char16_t*, std::int32_t, Icu::LocaleByteSink*, void*, std::int32_t*);
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t*, const std::uint8_t*, const char16_t*, std::int32_t, Icu::LocaleByteSink*, void*, std::int32_t*);
void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(
    std::int32_t, std::int32_t, Icu::LocaleByteSink*, void*);
void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(
    std::int32_t, Icu::LocaleByteSink*);
void APS5_VABI _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
    const std::uint8_t*, std::int32_t, Icu::LocaleByteSink*, std::uint32_t, void*);
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t*, const std::uint8_t*, Icu::LocaleByteSink*, std::uint32_t, void*, std::int32_t*);
}
