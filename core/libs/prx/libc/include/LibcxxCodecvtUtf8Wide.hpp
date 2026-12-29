#pragma once

#include "general/VabiMacros.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"

#include <cstddef>

extern const LibcException::MultipleTypeRecord<2> libcxxWideCodecvtType_nid_no_patch;

extern "C" {

extern const LibcException::TypeRecord _ZTINSt3__114__codecvt_utf8IwEE_nid_postfix;

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE6do_outER11__mbstate_tPKwS5_RS5_PcS7_RS7__nid_postfix(const void* self, void* state, const char16_t* from, const char16_t* fromEnd, const char16_t** fromNext, char* to, char* toEnd, char** toNext);
int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE5do_inER11__mbstate_tPKcS5_RS5_PwS7_RS7__nid_postfix(const void* self, void* state, const char* from, const char* fromEnd, const char** fromNext, char16_t* to, char16_t* toEnd, char16_t** toNext);
int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE10do_unshiftER11__mbstate_tPcS4_RS4__nid_postfix(const void* self, void* state, char* to, char* toEnd, char** toNext);
int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE11do_encodingEv_nid_postfix(const void* self);
bool APS5_VABI _ZNKSt3__114__codecvt_utf8IwE16do_always_noconvEv_nid_postfix(const void* self);
int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE9do_lengthER11__mbstate_tPKcS5_m_nid_postfix(const void* self, void* state, const char* from, const char* fromEnd, std::size_t max);
int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(const void* self);
void APS5_VABI _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(GuestLocale::LibcxxFacet* self, std::size_t refs);
void APS5_VABI _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(GuestLocale::LibcxxFacet* self);

}
