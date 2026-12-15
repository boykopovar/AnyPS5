#pragma once
#include "prx/libSceIcu/include/Char16Ptr.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(void*, const Icu::ConstChar16Ptr*, std::int32_t,
                                                                                            std::int32_t);
void APS5_VABI _ZN6icu_6810NormalizerC2ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(void*, const Icu::ConstChar16Ptr*, std::int32_t,
                                                                                            std::int32_t);
void APS5_VABI _ZN6icu_6810NormalizerC1ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(void*, const void*, std::int32_t);
void APS5_VABI _ZN6icu_6810NormalizerC2ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(void*, const void*, std::int32_t);
void APS5_VABI _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6810NormalizerC2ERKS0__nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6810NormalizerD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810NormalizerD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810NormalizerD2Ev_nid_postfix(void*);
void* APS5_VABI _ZNK6icu_6810Normalizer5cloneEv_nid_postfix(const void*);
std::int8_t APS5_VABI _ZNK6icu_6810NormalizereqERKS0__nid_postfix(const void*, const void*);
std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6810Normalizer10startIndexEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8endIndexEv_nid_postfix(const void*);
void APS5_VABI _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8getUModeEv_nid_postfix(const void*);
void APS5_VABI _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(void*, std::int32_t, std::int8_t);
std::int8_t APS5_VABI _ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(const void*, std::int32_t);
void APS5_VABI _ZN6icu_6810Normalizer4initEv_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(void*);
}
