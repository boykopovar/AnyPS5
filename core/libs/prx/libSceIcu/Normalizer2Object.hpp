#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct LocaleByteSink;
struct Normalizer2;
} // namespace Icu

extern "C" {
void APS5_VABI _ZN6icu_6811Normalizer2D2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6811Normalizer2D1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6811Normalizer2D0Ev_nid_postfix(void* self);
std::int8_t APS5_VABI _ZNK6icu_6811Normalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t codePoint, void* decomposition);
void APS5_VABI _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t options, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error);
}
