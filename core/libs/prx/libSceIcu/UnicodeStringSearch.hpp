#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct UnicodeString;
} // namespace Icu

extern "C" {
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEDs_nid_postfix(const Icu::UnicodeString*, char16_t);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEi_nid_postfix(const Icu::UnicodeString*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEiii_nid_postfix(const Icu::UnicodeString*, std::int32_t, std::int32_t,
                                                                               std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEPKDsii_nid_postfix(const Icu::UnicodeString*, const char16_t*,
                                                                                  std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfERKS0__nid_postfix(const Icu::UnicodeString*,
                                                                                 const Icu::UnicodeString*);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfERKS0_ii_nid_postfix(const Icu::UnicodeString*,
                                                                                   const Icu::UnicodeString*, std::int32_t,
                                                                                   std::int32_t);
}
