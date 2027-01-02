#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

struct UTrie2;

namespace Icu {
using Trie2EnumValue = std::uint32_t (APS5_VABI*)(const void*, std::uint32_t);
using Trie2EnumRange = std::int8_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, std::uint32_t);
} // namespace Icu

extern "C" {
UTrie2* APS5_VABI utrie2_openFromSerialized_nid_postfix(std::int32_t, const void*, std::int32_t, std::int32_t*, std::int32_t*);
UTrie2* APS5_VABI utrie2_openDummy_nid_postfix(std::int32_t, std::uint32_t, std::uint32_t, std::int32_t*);
void APS5_VABI utrie2_close_nid_postfix(UTrie2*);
std::uint32_t APS5_VABI utrie2_get32_nid_postfix(const UTrie2*, std::int32_t);
std::uint32_t APS5_VABI utrie2_get32FromLeadSurrogateCodeUnit_nid_postfix(const UTrie2*, std::int32_t);
std::int8_t APS5_VABI utrie2_isFrozen_nid_postfix(const UTrie2*);
std::int32_t APS5_VABI utrie2_serialize_nid_postfix(const UTrie2*, void*, std::int32_t, std::int32_t*);
void APS5_VABI utrie2_enum_nid_postfix(const UTrie2*, Icu::Trie2EnumValue, Icu::Trie2EnumRange, const void*);
void APS5_VABI utrie2_enumForLeadSurrogate_nid_postfix(const UTrie2*, std::int32_t, Icu::Trie2EnumValue, Icu::Trie2EnumRange, const void*);
std::int32_t APS5_VABI utrie2_internalU8NextIndex_nid_postfix(const UTrie2*, std::int32_t, const std::uint8_t*, const std::uint8_t*);
std::int32_t APS5_VABI utrie2_internalU8PrevIndex_nid_postfix(const UTrie2*, std::int32_t, const std::uint8_t*, const std::uint8_t*);
}
