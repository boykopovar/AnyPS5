#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct Normalizer2;
struct Normalizer2Impl;
} // namespace Icu

extern "C" {
const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer211getInstanceEPKcS2_19UNormalization2ModeR10UErrorCode_nid_postfix(
    const char*, const char*, std::int32_t, std::int32_t*);
const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(std::int32_t*);
const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer215getNFKDInstanceER10UErrorCode_nid_postfix(std::int32_t*);
const Icu::Normalizer2* APS5_VABI _ZN6icu_6818Normalizer2Factory14getFCCInstanceER10UErrorCode_nid_postfix(std::int32_t*);
const Icu::Normalizer2* APS5_VABI _ZN6icu_6818Normalizer2Factory14getFCDInstanceER10UErrorCode_nid_postfix(std::int32_t*);
const Icu::Normalizer2Impl* APS5_VABI _ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(std::int32_t*);
}
