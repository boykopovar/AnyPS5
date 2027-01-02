#pragma once

#include <cstddef>
#include <cstdint>
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <streambuf>

struct GuestLocaleFacade;

namespace LibcException {
struct ExceptionObject;
struct SystemErrorObject;
struct ErrorCode;
}

extern "C" {

void APS5_VABI _ZNSt12system_errorC2ESt10error_codePKc_nid_no_patch(LibcException::SystemErrorObject* self, LibcException::ErrorCode code, const char* message);
void APS5_VABI _ZNSt13bad_exceptionD1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt13bad_exceptionD2Ev_nid_no_patch(void* self);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_no_patch();
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5_LockEv_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE6setbufEPci_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekoffElNSt5_IosbIiE8_SeekdirENS4_9_OpenmodeE_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_no_patch();
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE5_LockEv_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE6setbufEPwi_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch();
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE8overflowEi_nid_postfix(void* self, int character);
int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9pbackfailEi_nid_postfix(void* self, int character);
void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(void* self);
int APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_no_patch();
int APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_no_patch();
std::streamsize APS5_VABI _ZNSt15basic_streambufIcSt11char_traitsIcEE9showmanycEv_nid_no_patch(std::basic_streambuf<char>*);
std::streamsize APS5_VABI _ZNSt15basic_streambufIwSt11char_traitsIwEE9showmanycEv_nid_no_patch(std::basic_streambuf<wchar_t>*);
void APS5_VABI _ZNSt5ctypeIwED0Ev_nid_no_patch(GuestLocale::CtypeFacet* self);
void APS5_VABI _ZNSt6_WinitC1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt6_WinitC2Ev_nid_no_patch(void* self);
GuestLocaleFacade* APS5_VABI _ZNSt6locale5emptyEv_nid_no_patch(GuestLocaleFacade* result);
int APS5_VABI _ZNSt6locale7_Locimp8_MakelocERKSt8_LocinfoiPS0_PKS__nid_no_patch();
int APS5_VABI _ZNSt6locale7_Locimp9_MakewlocERKSt8_LocinfoiPS0_PKS__nid_no_patch();
int APS5_VABI _ZNSt6locale7_Locimp9_MakexlocERKSt8_LocinfoiPS0_PKS__nid_no_patch();
void APS5_VABI _ZNSt6locale7_LocimpD1Ev_nid_no_patch(GuestLocale::Implementation* self);
void APS5_VABI _ZNSt6locale7_LocimpD2Ev_nid_no_patch(GuestLocale::Implementation* self);
void APS5_VABI _ZNSt6localeD1Ev_nid_no_patch(GuestLocaleFacade* self);
void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7codecvtIDsc9_MbstatetED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7codecvtIwc9_MbstatetED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7collateIcED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7collateIcED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7collateIwED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7collateIwED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7collateIwED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_no_patch(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_no_patch(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch(void* self, const void* info, std::size_t refs);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8ios_base4InitC1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8ios_base4InitD1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8ios_base4InitD2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8messagesIcE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt8messagesIcED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8messagesIcED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8messagesIwED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8messagesIwED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8numpunctIcE5_TidyEv_nid_no_patch(void* self);
void APS5_VABI _ZNSt8numpunctIcED1Ev_nid_no_patch(GuestLocale::NumpunctFacet* self);
void APS5_VABI _ZNSt8numpunctIwE5_TidyEv_nid_no_patch(void* self);
int APS5_VABI _ZNSt8numpunctIwEC1EPKcmb_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwEC1ERKSt8_Locinfomb_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwEC1Em_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwEC2EPKcmb_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwEC2ERKSt8_Locinfomb_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwEC2Em_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwED0Ev_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwED1Ev_nid_no_patch();
int APS5_VABI _ZNSt8numpunctIwED2Ev_nid_no_patch();
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_TidyEv_nid_no_patch(void* self);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2EPKcm_nid_no_patch(GuestLocale::Facet* self, const char* localeName, std::size_t refs);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_TidyEv_nid_no_patch(void* self);
void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self);
int APS5_VABI _ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_Eb_nid_no_patch();
int APS5_VABI _ZNSt9basic_iosIwSt11char_traitsIwEE4initEPSt15basic_streambufIwS1_Eb_nid_no_patch();
void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9type_infoD0Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9type_infoD1Ev_nid_no_patch(void* self);
void APS5_VABI _ZNSt9type_infoD2Ev_nid_no_patch(void* self);
[[noreturn]] void APS5_VABI _ZSt10_Rng_abortPKc_nid_no_patch(const char* message);
[[noreturn]] void APS5_VABI _ZSt14_Debug_messagePKcS0_j_nid_no_patch(const char* message, const char* file, std::uint32_t line);
[[noreturn]] void APS5_VABI _ZSt6_ThrowRKSt9exception_nid_no_patch(const LibcException::ExceptionObject* error);
std::size_t APS5_VABI _ZSt9_LStrxfrmIcEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch(char* first1, char* last1, const char* first2, const char* last2, const void* collvec);
std::size_t APS5_VABI _ZSt9_LStrxfrmIwEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch(char16_t* first1, char16_t* last1, const char16_t* first2, const char16_t* last2, const void* collvec);
int APS5_VABI __atomic_compare_exchange_n_nid_postfix();
int APS5_VABI __atomic_exchange_n_nid_postfix();
int APS5_VABI __atomic_store_n_nid_postfix();
void APS5_VABI _init_tls_nid_no_patch(void);
std::uint64_t APS5_VABI _malloc_finalize_lv2_nid_no_patch(void);
int APS5_VABI _malloc_init_lv2_nid_no_patch();
int APS5_VABI _malloc_init_nid_no_patch();
int APS5_VABI _malloc_postfork_nid_no_patch();
int APS5_VABI _malloc_prefork_nid_no_patch();
int APS5_VABI _new_setup_nid_no_patch(const void* table);
void APS5_VABI _rtld_atfork_pre_nid_no_patch(int* locks);
void APS5_VABI _rtld_error_nid_no_patch(const char* format, ...);
int APS5_VABI _rtld_get_stack_prot_nid_no_patch(void);
void APS5_VABI _rtld_thread_init_nid_no_patch(void* lockInfo);
std::uint64_t APS5_VABI _sceLibcGetMallocParam_nid_no_patch(void);
int APS5_VABI backtrace_game_nid_no_patch();
int APS5_VABI clock_1700_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_GG6441JdYkA_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_QZ9YgTk_plus_yrE_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_bGuDd3kWVKQ_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_f9LVyN8Ky8g_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_o1Ez0fsXvhI_nid_no_patch();
int APS5_VABI libSceLibcInternalUnknown_wUqJ0psUjDo_nid_no_patch();

}
