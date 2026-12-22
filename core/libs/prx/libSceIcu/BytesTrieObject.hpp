#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct BytesTrieObject {
    std::uint8_t* ownedArray;
    const std::uint8_t* bytes;
    const std::uint8_t* pos;
    std::int32_t remainingMatchLength;
};

}

extern "C" {
void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrieObject* self, const void* trieBytes);
void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrieObject* self, void* adoptBytes, const void* trieBytes);
void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrieObject* self, const Icu::BytesTrieObject* other);
std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrieObject* self);
Icu::BytesTrieObject* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrieObject* self, std::uint64_t state);
void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrieObject* self);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* pos, std::int32_t leadByte);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* pos);
}
