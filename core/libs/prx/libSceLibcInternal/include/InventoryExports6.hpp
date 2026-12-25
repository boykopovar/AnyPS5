#pragma once

#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED1Ev_nid_postfix();
std::size_t APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(void* self);
bool APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(void* self);
void APS5_VABI _ZNSt7codecvtIwc9_MbstatetED0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8numpunctIcEC1EPKcmb_nid_postfix(GuestLocale::NumpunctFacet* self, const char* name, std::size_t references, bool isDefault);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix();
std::size_t APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix();
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7seekoffElNSt5_IosbIiE8_SeekdirENS4_9_OpenmodeE_nid_postfix();
void APS5_VABI _ZNSt24_Iostream_error_categoryD0Ev_nid_postfix(void* self);
int APS5_VABI _ZSt9_LStrcollIwEiPKT_S2_S2_S2_PKSt8_Collvec_nid_postfix(const char16_t* first1, const char16_t* last1, const char16_t* first2, const char16_t* last2, const void* collvec);
void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(void* self, const GuestLocale::Implementation* const* locale);
int APS5_VABI sceLibcPafMspaceGetFooterValue_nid_postfix();
int APS5_VABI sceLibcInternalMemoryGetWakeAddr_nid_postfix();
int APS5_VABI __atomic_load_n_nid_postfix();
void APS5_VABI _ZNSt8messagesIwED0Ev_nid_postfix(void* self);
int APS5_VABI malloc_check_memory_bounds_nid_postfix();
GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIwEEEm_nid_postfix(GuestLocale::OutputIterator out, const std::uint16_t* source, std::size_t count);
void APS5_VABI _ZNSt8messagesIcED0Ev_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE5uflowEv_nid_postfix();
std::size_t APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
int APS5_VABI sceLibcInternalMemoryMutexEnable_nid_postfix();
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE4syncEv_nid_postfix(void* self);
void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7_UnlockEv_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE5imbueERKSt6locale_nid_postfix();
void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8numpunctIcED0Ev_nid_postfix(GuestLocale::NumpunctFacet* self);
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7_UnlockEv_nid_postfix(void* self);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt8ios_base4InitC2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt6_WinitD2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt6_WinitD1Ev_nid_postfix(void* self);
int APS5_VABI _ZSt9_LStrcollIcEiPKT_S2_S2_S2_PKSt8_Collvec_nid_postfix(const char* first1, const char* last1, const char* first2, const char* last2, const void* collvec);
void APS5_VABI _ZNSt8numpunctIcEC2ERKSt8_Locinfomb_nid_postfix(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault);
void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev_nid_postfix();
int APS5_VABI __srefill_nid_postfix();
int APS5_VABI malloc_get_footer_value_nid_postfix();
int APS5_VABI malloc_get_malloc_state_nid_postfix();
int APS5_VABI malloc_report_memory_blocks_nid_postfix();
int APS5_VABI sceLibcMspaceGetAddressRanges_nid_postfix();
int APS5_VABI sceLibcPafMspaceMallocUsableSize_nid_postfix();
void APS5_VABI _ZNSt8numpunctIcED2Ev_nid_postfix(GuestLocale::NumpunctFacet* self);
void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_postfix(void* self, const void* info, std::size_t refs);
void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_postfix(void* self);

int APS5_VABI _ZNSt7collateIcE5_InitERKSt8_Locinfo_nid_postfix();
int APS5_VABI _ZSt15_sceLibcLocinfoPKc_nid_postfix();
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_postfix(void* self, int character);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9pbackfailEi_nid_postfix(void* self, int character);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_postfix(void* self);
int APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix();
int APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix();
int APS5_VABI _ZNSt5ctypeIwED1Ev_nid_postfix();
int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1EPKcm_nid_postfix();
int APS5_VABI _ZNSt6locale7_LocimpC1Eb_nid_postfix();
int APS5_VABI _ZNSt8numpunctIwE5_InitERKSt8_Locinfob_nid_postfix();
int APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix();
int APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix();
int APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix();
int APS5_VABI _ZNSt7collateIwEC1Em_nid_postfix();
int APS5_VABI _ZNSt6locale7_LocimpD0Ev_nid_postfix();
int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix();
int APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix();
}
