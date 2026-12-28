#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void* APS5_VABI ubrk_open(std::int32_t, const char*, const char16_t*, std::int32_t, std::int32_t*);
void APS5_VABI ubrk_close(void*);
void APS5_VABI ubrk_setText(void*, const char16_t*, std::int32_t, std::int32_t*);
void APS5_VABI ubrk_setUText(void*, struct UText*, std::int32_t*);
void APS5_VABI ubrk_refreshUText_nid_postfix(void*, struct UText*, std::int32_t*);
std::int32_t APS5_VABI ubrk_first(void*);
std::int32_t APS5_VABI ubrk_last(void*);
std::int32_t APS5_VABI ubrk_next(void*);
std::int32_t APS5_VABI ubrk_previous(void*);
std::int32_t APS5_VABI ubrk_current(const void*);
std::int32_t APS5_VABI ubrk_following(void*, std::int32_t);
std::int32_t APS5_VABI ubrk_preceding(void*, std::int32_t);
std::int8_t APS5_VABI ubrk_isBoundary(void*, std::int32_t);
std::int32_t APS5_VABI ubrk_getRuleStatus(void*);
std::int32_t APS5_VABI ubrk_getRuleStatusVec_nid_postfix(void*, std::int32_t*, std::int32_t, std::int32_t*);
const char* APS5_VABI ubrk_getLocaleByType_nid_postfix(const void*, std::int32_t, std::int32_t*);
void* APS5_VABI ubrk_safeClone_nid_postfix(const void*, void*, std::int32_t*, std::int32_t*);
std::int32_t APS5_VABI ubrk_countAvailable();
const char* APS5_VABI ubrk_getAvailable(std::int32_t);
}
