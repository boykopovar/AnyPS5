#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>
#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/CodecvtUtf.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/TimeGetFields.hpp"
#include <mutex>

namespace {

std::mutex standardStreamInitMutex;
int narrowStreamInitCount = -1;
int wideStreamInitCount = -1;

void CountStandardStreamInit(int& count) {
    std::lock_guard lock(standardStreamInitMutex);
    count = count < 0 ? 1 : count + 1;
}

void ReleaseStandardStreamInit(int& count) {
    int remaining = 0;
    {
        std::lock_guard lock(standardStreamInitMutex);
        remaining = --count;
    }
    if (remaining != 0) return;
    for (FileStream* stream : {&_Stdout_nid_postfix, &_Stderr_nid_postfix}) {
        if (stream->IsOpen()) fflush_nid_postfix(stream);
    }
}

}

extern "C" {

[[noreturn]] void abort_nid_postfix(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);

int APS5_VABI _ZNKSt22_System_error_category23default_error_conditionEi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ww3UUl317Ng", _ZNKSt22_System_error_category23default_error_conditionEi_nid_no_patch);

int APS5_VABI _ZNKSt22_System_error_category7messageEi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("HpAlvhNKb2Y", _ZNKSt22_System_error_category7messageEi_nid_no_patch);

void APS5_VABI _ZNSt12system_errorC2ESt10error_codePKc_nid_no_patch(LibcException::SystemErrorObject* self, LibcException::ErrorCode code, const char* message) {
    LibcExceptionConstructSystemError_nid_no_patch(self, code, message);
}
APS5_EXPORT("oly3wSwEJ2A", _ZNSt12system_errorC2ESt10error_codePKc_nid_no_patch);

void APS5_VABI _ZNSt13bad_exceptionD1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("t6egllDqQ2M", _ZNSt13bad_exceptionD1Ev_nid_no_patch);

void APS5_VABI _ZNSt13bad_exceptionD2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("iWNC2tkDgxw", _ZNSt13bad_exceptionD2Ev_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("VNaqectsZNs", _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("jfr41GGp2jA", _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE6setbufEPci_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("SYFNsz9K2rs", _ZNSt13basic_filebufIcSt11char_traitsIcEE6setbufEPci_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekoffElNSt5_IosbIiE8_SeekdirENS4_9_OpenmodeE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("7oio2Gs1GNk", _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekoffElNSt5_IosbIiE8_SeekdirENS4_9_OpenmodeE_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("rsS5cBMihAM", _ZNSt13basic_filebufIcSt11char_traitsIcEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("oYMRgkQHoJM", _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED0Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MYCRRmc7cDA", _ZNSt13basic_filebufIcSt11char_traitsIcEED0Ev_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED1Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Yc2gZRtDeNQ", _ZNSt13basic_filebufIcSt11char_traitsIcEED1Ev_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEED2Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("gOxGOQmSVU0", _ZNSt13basic_filebufIcSt11char_traitsIcEED2Ev_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE6setbufEPwi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wAcnCK2HCeI", _ZNSt13basic_filebufIwSt11char_traitsIwEE6setbufEPwi_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("10VcrHqHAlw", _ZNSt13basic_filebufIwSt11char_traitsIwEE7seekposESt4fposI9_MbstatetENSt5_IosbIiE9_OpenmodeE_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE8overflowEi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PjH5dZGfQHQ", _ZNSt13basic_filebufIwSt11char_traitsIwEE8overflowEi_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9pbackfailEi_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("NeiFvKblpZM", _ZNSt13basic_filebufIwSt11char_traitsIwEE9pbackfailEi_nid_no_patch);

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("JJ-mkOhdook", _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_no_patch);

int APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("4GbIwW5u5us", _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_no_patch);

int APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MB1VCygerRU", _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_no_patch);

std::streamsize APS5_VABI _ZNSt15basic_streambufIcSt11char_traitsIcEE9showmanycEv_nid_no_patch(std::basic_streambuf<char>*) {
    return 0;
}
APS5_EXPORT("IAEl1Ta7yVU", _ZNSt15basic_streambufIcSt11char_traitsIcEE9showmanycEv_nid_no_patch);

std::streamsize APS5_VABI _ZNSt15basic_streambufIwSt11char_traitsIwEE9showmanycEv_nid_no_patch(std::basic_streambuf<wchar_t>*) {
    return 0;
}
APS5_EXPORT("olsoiZsezkk", _ZNSt15basic_streambufIwSt11char_traitsIwEE9showmanycEv_nid_no_patch);


int APS5_VABI _ZNSt24_Iostream_error_categoryD1Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("27Z-Cx1jbkU", _ZNSt24_Iostream_error_categoryD1Ev_nid_no_patch);



int APS5_VABI _ZNSt5ctypeIwED0Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("zOPA5qnbW2U", _ZNSt5ctypeIwED0Ev_nid_no_patch);

void APS5_VABI _ZNSt6_WinitC1Ev_nid_no_patch(void*) {
    CountStandardStreamInit(wideStreamInitCount);
}

void APS5_VABI _ZNSt6_WinitD1Ev_nid_postfix(void*) {
    ReleaseStandardStreamInit(wideStreamInitCount);
}

void APS5_VABI _ZNSt6_WinitD2Ev_nid_postfix(void*) {
    ReleaseStandardStreamInit(wideStreamInitCount);
}
APS5_EXPORT("-Bl9-SZ2noc", _ZNSt6_WinitC1Ev_nid_no_patch);

void APS5_VABI _ZNSt6_WinitC2Ev_nid_no_patch(void* self) {
    _ZNSt6_WinitC1Ev_nid_no_patch(self);
}
APS5_EXPORT("57mMrw0l-40", _ZNSt6_WinitC2Ev_nid_no_patch);

int APS5_VABI _ZNSt6locale5emptyEv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("K-5mtupQZ4g", _ZNSt6locale5emptyEv_nid_no_patch);

int APS5_VABI _ZNSt6locale7_Locimp8_MakelocERKSt8_LocinfoiPS0_PKS__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("5r801ZWiJJI", _ZNSt6locale7_Locimp8_MakelocERKSt8_LocinfoiPS0_PKS__nid_no_patch);

int APS5_VABI _ZNSt6locale7_Locimp9_MakewlocERKSt8_LocinfoiPS0_PKS__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("BcbHFSrcg3Y", _ZNSt6locale7_Locimp9_MakewlocERKSt8_LocinfoiPS0_PKS__nid_no_patch);

int APS5_VABI _ZNSt6locale7_Locimp9_MakexlocERKSt8_LocinfoiPS0_PKS__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("fkFGlPdquqI", _ZNSt6locale7_Locimp9_MakexlocERKSt8_LocinfoiPS0_PKS__nid_no_patch);

int APS5_VABI _ZNSt6locale7_LocimpD1Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("aD-iqbVlHmQ", _ZNSt6locale7_LocimpD1Ev_nid_no_patch);

int APS5_VABI _ZNSt6locale7_LocimpD2Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("So6gSmJMYDs", _ZNSt6locale7_LocimpD2Ev_nid_no_patch);

int APS5_VABI _ZNSt6localeD1Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("pMWnITHysPc", _ZNSt6localeD1Ev_nid_no_patch);

void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED0Ev_nid_no_patch(void* self) {
    CodecvtUtf32Delete_nid_no_patch(self);
}
APS5_EXPORT("vwMx2NhWdLw", _ZNSt7codecvtIDic9_MbstatetED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("TuhGCIxgLvA", _ZNSt7codecvtIDic9_MbstatetED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7codecvtIDsc9_MbstatetED0Ev_nid_no_patch(void* self) {
    CodecvtUtf16Delete_nid_no_patch(self);
}
APS5_EXPORT("zYHryd8vd0w", _ZNSt7codecvtIDsc9_MbstatetED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7codecvtIcc9_MbstatetED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("djNkrJKTb6Q", _ZNSt7codecvtIcc9_MbstatetED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7codecvtIwc9_MbstatetED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("0fkFA3za2N8", _ZNSt7codecvtIwc9_MbstatetED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7collateIcED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("8pXCeme0FC4", _ZNSt7collateIcED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7collateIcED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("dP5zwQ2Yc8g", _ZNSt7collateIcED2Ev_nid_no_patch);

int APS5_VABI _ZNSt7collateIwE5_InitERKSt8_Locinfo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("LxKs-IGDsFU", _ZNSt7collateIwE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt7collateIwEC1EPKcm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("fjHAU8OSaW8", _ZNSt7collateIwEC1EPKcm_nid_no_patch);

int APS5_VABI _ZNSt7collateIwEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wggIIjWSt-E", _ZNSt7collateIwEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7collateIwEC2EPKcm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PSAw7g1DD24", _ZNSt7collateIwEC2EPKcm_nid_no_patch);

int APS5_VABI _ZNSt7collateIwEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("2PoQu-K2qXk", _ZNSt7collateIwEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7collateIwEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("HQbgeUdQyyw", _ZNSt7collateIwEC2Em_nid_no_patch);

void APS5_VABI _ZNSt7collateIwED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("ig4VDIRc21Q", _ZNSt7collateIwED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7collateIwED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("ZO3a6HfALTQ", _ZNSt7collateIwED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7collateIwED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("84wIPnwBGiU", _ZNSt7collateIwED2Ev_nid_no_patch);

int APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("uXj-oWD2334", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("yAobGI2Whrg", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("RNmYVYlZvv8", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("-1G1iE3KyGI", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("kAay0hfgDJs", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("6S8jzWWGcWo", _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("4MHgRGOKOXY", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("0UPU3kvxWb0", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("18rLbEV-NQs", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("e3shgCIZxRc", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("-+RKa3As0gE", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("aHDdLa7jA1U", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("Zbaaq-d70ms", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("bwVJf3kat9c", _ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("BbJ4naWZeRw", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Hg1im-rUeHc", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("LAEVU8cBSh4", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Mniutm2JL2M", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("aOK5ucXO-5g", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("WoCt9o2SYHw", _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch(void* self, const void* info, std::size_t refs) {
    _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(
        static_cast<GuestLocale::Facet*>(self), static_cast<const GuestLocale::LocinfoStorage*>(info), refs);
}
APS5_EXPORT("Ky+C-qbKcX0", _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch);

void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("jyXTVnmlJD4", _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("WiUy3dEtCOQ", _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("6hV3y21d59k", _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch);

int APS5_VABI _ZNSt8_Locinfo8_AddcatsEiPKc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("WkAsdy5CUAo", _ZNSt8_Locinfo8_AddcatsEiPKc_nid_no_patch);

int APS5_VABI _ZNSt8_LocinfoC1ERKSs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("2aSk2ruCP0E", _ZNSt8_LocinfoC1ERKSs_nid_no_patch);

int APS5_VABI _ZNSt8_LocinfoC2ERKSs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ReK9U6EUWuU", _ZNSt8_LocinfoC2ERKSs_nid_no_patch);

int APS5_VABI _ZNSt8_LocinfoC2EiPKc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("i180MNC9p4c", _ZNSt8_LocinfoC2EiPKc_nid_no_patch);

void APS5_VABI _ZNSt8ios_base4InitC1Ev_nid_no_patch(void*) {
    CountStandardStreamInit(narrowStreamInitCount);
}
APS5_EXPORT("sqWytnhYdEg", _ZNSt8ios_base4InitC1Ev_nid_no_patch);

void APS5_VABI _ZNSt8ios_base4InitD1Ev_nid_no_patch(void*) {
    ReleaseStandardStreamInit(narrowStreamInitCount);
}
APS5_EXPORT("kxXCvcat1cM", _ZNSt8ios_base4InitD1Ev_nid_no_patch);

void APS5_VABI _ZNSt8ios_base4InitD2Ev_nid_postfix(void*) {
    ReleaseStandardStreamInit(narrowStreamInitCount);
}

int APS5_VABI _ZNSt8ios_base5clearENSt5_IosbIiE8_IostateEb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("QXJCcrXoqpU", _ZNSt8ios_base5clearENSt5_IosbIiE8_IostateEb_nid_no_patch);

void APS5_VABI _ZNSt8messagesIcE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("eLB2+1+mVvg", _ZNSt8messagesIcE5_InitERKSt8_Locinfo_nid_no_patch);

void APS5_VABI _ZNSt8messagesIcED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("34mi8lteNTs", _ZNSt8messagesIcED1Ev_nid_no_patch);

void APS5_VABI _ZNSt8messagesIcED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("yDdbQr1oLOc", _ZNSt8messagesIcED2Ev_nid_no_patch);

void APS5_VABI _ZNSt8messagesIwED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("6sAaleB7Zgk", _ZNSt8messagesIwED1Ev_nid_no_patch);

void APS5_VABI _ZNSt8messagesIwED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("I-e7Dxo087A", _ZNSt8messagesIwED2Ev_nid_no_patch);

void APS5_VABI _ZNSt8numpunctIcE5_TidyEv_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("fFnht9SPed8", _ZNSt8numpunctIcE5_TidyEv_nid_no_patch);

void APS5_VABI _ZNSt8numpunctIcED1Ev_nid_no_patch(GuestLocale::NumpunctFacet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    NumpunctDestroy_nid_no_patch(self);
}
APS5_EXPORT("qEob3o53s2M", _ZNSt8numpunctIcED1Ev_nid_no_patch);

void APS5_VABI _ZNSt8numpunctIwE5_TidyEv_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("2YCDWkuFEy8", _ZNSt8numpunctIwE5_TidyEv_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC1EPKcmb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("H+T2VJ91dds", _ZNSt8numpunctIwEC1EPKcmb_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC1ERKSt8_Locinfomb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("s1EM2NdPf0Y", _ZNSt8numpunctIwEC1ERKSt8_Locinfomb_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("XOgjMgZ3fjo", _ZNSt8numpunctIwEC1Em_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC2EPKcmb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("m4kEqv7eGVY", _ZNSt8numpunctIwEC2EPKcmb_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC2ERKSt8_Locinfomb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MQJQCxbLfM0", _ZNSt8numpunctIwEC2ERKSt8_Locinfomb_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ElKI+ReiehU", _ZNSt8numpunctIwEC2Em_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwED0Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("VHBnRBxBg5E", _ZNSt8numpunctIwED0Ev_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwED1Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("lzK3uL1rWJY", _ZNSt8numpunctIwED1Ev_nid_no_patch);

int APS5_VABI _ZNSt8numpunctIwED2Ev_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("XDm4jTtoEbo", _ZNSt8numpunctIwED2Ev_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_TidyEv_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("+yrOX7MgVlk", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_TidyEv_nid_no_patch);

int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("iO5AOflrTaA", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2EPKcm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("M0n7l76UVyE", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2EPKcm_nid_no_patch);

int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("l7OtvplI42U", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("dU8Q2yzFNQg", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self) {
    _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(static_cast<GuestLocale::Facet*>(self));
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("mmq9OwwYx74", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self) {
    _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(static_cast<GuestLocale::Facet*>(self));
}
APS5_EXPORT("Cp9ksNOeun8", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_TidyEv_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("ImblNB7fVVU", _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_TidyEv_nid_no_patch);

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self) {
    _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(static_cast<GuestLocale::Facet*>(self));
}
APS5_EXPORT("QTgRx1NTp6o", _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch);

int APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("oi3kpQPqpMY", _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("b1LciG4lUUk", _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_Eb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UQPicLg8Sx8", _ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_Eb_nid_no_patch);

int APS5_VABI _ZNSt9basic_iosIwSt11char_traitsIwEE4initEPSt15basic_streambufIwS1_Eb_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("uqLGWOX7-YE", _ZNSt9basic_iosIwSt11char_traitsIwEE4initEPSt15basic_streambufIwS1_Eb_nid_no_patch);

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("6zg3ziZ4Qis", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MSSvHmcbs3g", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch);

int APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("7NQGsY7VY3c", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("YGPopdkhujM", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("iWtXRduTjHA", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("f+1EaDVL5C4", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("b9QSruV4nnc", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("CClObiVHzDY", _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("JOj6qfc4VLs", _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ej+44l1PjjY", _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_no_patch);

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("RB3ratfpZDc", _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("a6yvHMSqsV0", _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("7ZmeGHyM6ew", _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIcEEEm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("66AuqgLnsQE", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIcEEEm_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_RepES3_cm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("1dY2KJfkgMM", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_RepES3_cm_nid_no_patch);

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("riBxNiKLvI0", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("w9fCz0pbHdw", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("mdYczJb+bb0", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Qi5fpNt5+T0", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("b2na0Dzd5j8", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

int APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("XqbpfYmAZB4", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("s2zG12AYKTg", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("AnE9WWbyWkM", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_no_patch);

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("MuACiCSA8-s", _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_no_patch);

int APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_RepES3_wm_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("6QU40olMkOM", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_RepES3_wm_nid_no_patch);

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch(void* self, const void* locinfo) {
    (void)self;
    (void)locinfo;
}
APS5_EXPORT("kJmdxo4uM+8", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_no_patch);

int APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("0sHarDG9BY4", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_no_patch);

int APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("rme+Po9yI5M", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_no_patch);

int APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("jIvWFH24Bjw", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("4+oswXtp7PQ", _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_no_patch);

void APS5_VABI _ZNSt9type_infoD0Ev_nid_no_patch(void* self) {
    _ZdlPv_nid_postfix(self);
}
APS5_EXPORT("N5nZ3wQw+Vc", _ZNSt9type_infoD0Ev_nid_no_patch);

void APS5_VABI _ZNSt9type_infoD1Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("LLssoYjMOow", _ZNSt9type_infoD1Ev_nid_no_patch);

void APS5_VABI _ZNSt9type_infoD2Ev_nid_no_patch(void* self) {
    (void)self;
}
APS5_EXPORT("zb3436295XU", _ZNSt9type_infoD2Ev_nid_no_patch);

[[noreturn]] void APS5_VABI _ZSt10_Rng_abortPKc_nid_no_patch(const char* message) {
    if (message == nullptr) GuestFault_nid_no_patch("std::_Rng_abort with a null message");
    _Thrd_abort_nid_postfix(message);
}
APS5_EXPORT("VrWUXy1gqn8", _ZSt10_Rng_abortPKc_nid_no_patch);

int APS5_VABI _ZSt14_Debug_messagePKcS0_j_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Zn44KZgJtWY", _ZSt14_Debug_messagePKcS0_j_nid_no_patch);

[[noreturn]] void APS5_VABI _ZSt6_ThrowRKSt9exception_nid_no_patch(const LibcException::ExceptionObject* error) {
    using What = const char* (APS5_VABI *)(const void*);
    std::uintptr_t table = 0;
    What what = nullptr;
    if (!GuestCopyIn_nid_no_patch(&table, error, sizeof(table)) || table > std::numeric_limits<std::uintptr_t>::max() - 2 * sizeof(what) ||
        !GuestCopyIn_nid_no_patch(&what, reinterpret_cast<const void*>(table + 2 * sizeof(what)), sizeof(what)) || what == nullptr)
        GuestFault_nid_no_patch("std::_Throw with an unreadable exception or what callback");
    const char* message = what(error);
    fflush_nid_postfix(nullptr);
    fprintf_nid_postfix(&_Stderr_nid_postfix, "%s(%u) : error : %s\n", message, 0u, "exception");
    abort_nid_postfix(0, 0, 0, 0, 0, 0);
}
APS5_EXPORT("pDFe-IgbTPg", _ZSt6_ThrowRKSt9exception_nid_no_patch);

std::size_t APS5_VABI _ZSt9_LStrxfrmIcEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch(char* first1, char* last1, const char* first2, const char* last2, const void* collvec) {
    (void)collvec;
    if ((first1 == nullptr) != (last1 == nullptr) || last1 < first1 || (first2 == nullptr) != (last2 == nullptr) || last2 < first2)
        GuestFault_nid_no_patch(__func__);
    const auto length = static_cast<std::size_t>(last2 - first2);
    if (length == 0 || length > static_cast<std::size_t>(last1 - first1)) return length;
    std::vector<char> copy(length);
    if (!GuestCopyIn_nid_no_patch(copy.data(), first2, length)) GuestFault_nid_no_patch(__func__);
    if (!GuestCopyOut_nid_no_patch(first1, copy.data(), length)) GuestFault_nid_no_patch(__func__);
    return length;
}
APS5_EXPORT("V62E2Q8bJVY", _ZSt9_LStrxfrmIcEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch);

std::size_t APS5_VABI _ZSt9_LStrxfrmIwEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch(char16_t* first1, char16_t* last1, const char16_t* first2, const char16_t* last2, const void* collvec) {
    (void)collvec;
    if ((first1 == nullptr) != (last1 == nullptr) || last1 < first1 || (first2 == nullptr) != (last2 == nullptr) || last2 < first2)
        GuestFault_nid_no_patch(__func__);
    const auto length = static_cast<std::size_t>(last2 - first2);
    if (length == 0 || length > static_cast<std::size_t>(last1 - first1)) return length;
    std::vector<char16_t> copy(length);
    if (!GuestCopyIn_nid_no_patch(copy.data(), first2, length * sizeof(char16_t))) GuestFault_nid_no_patch(__func__);
    if (!GuestCopyOut_nid_no_patch(first1, copy.data(), length * sizeof(char16_t))) GuestFault_nid_no_patch(__func__);
    return length;
}
APS5_EXPORT("BloPUt1HCH0", _ZSt9_LStrxfrmIwEmPT_S1_PKS0_S3_PKSt8_Collvec_nid_no_patch);

int APS5_VABI __atomic_compare_exchange_n_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI __atomic_exchange_n_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI __atomic_store_n_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
}


void APS5_VABI _init_tls_nid_no_patch(void) {
}
APS5_EXPORT("6NCOqr3cD74", _init_tls_nid_no_patch);

std::uint64_t APS5_VABI _malloc_finalize_lv2_nid_no_patch(void) {
    return 0;
}
APS5_EXPORT("RnqlvEmvkdw", _malloc_finalize_lv2_nid_no_patch);

int APS5_VABI _malloc_init_lv2_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("20cUk0qX9zo", _malloc_init_lv2_nid_no_patch);

int APS5_VABI _malloc_init_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("z8GPiQwaAEY", _malloc_init_nid_no_patch);

int APS5_VABI _malloc_postfork_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("V94pLruduLg", _malloc_postfork_nid_no_patch);

int APS5_VABI _malloc_prefork_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("aLYyS4Kx6rQ", _malloc_prefork_nid_no_patch);

int APS5_VABI _new_setup_nid_no_patch(const void* table) {
    return CrtNewSetup_nid_no_patch(table);
}
APS5_EXPORT("KNNNbyRieqQ", _new_setup_nid_no_patch);

void APS5_VABI _rtld_atfork_pre_nid_no_patch(int* locks) {
    (void)locks;
}
APS5_EXPORT("i-7v8+UGglc", _rtld_atfork_pre_nid_no_patch);

void APS5_VABI _rtld_error_nid_no_patch(const char* format, ...) {
    (void)format;
}
APS5_EXPORT("dmHEVUqDYGw", _rtld_error_nid_no_patch);

int APS5_VABI _rtld_get_stack_prot_nid_no_patch(void) {
    return 7;
}
APS5_EXPORT("AdYYKgtPlqg", _rtld_get_stack_prot_nid_no_patch);

void APS5_VABI _rtld_thread_init_nid_no_patch(void* lockInfo) {
    (void)lockInfo;
    _rtld_error_nid_no_patch("Service unavailable");
}
APS5_EXPORT("gRw4XrztJ4Q", _rtld_thread_init_nid_no_patch);

std::uint64_t APS5_VABI _sceLibcGetMallocParam_nid_no_patch(void) {
    return 0;
}
APS5_EXPORT("1nZ4Xfnyp38", _sceLibcGetMallocParam_nid_no_patch);

int APS5_VABI backtrace_game_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("jFSmlgyyEUg", backtrace_game_nid_no_patch);

int APS5_VABI clock_1700_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("n8onIBR4Qdk", clock_1700_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_GG6441JdYkA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("GG6441JdYkA", libSceLibcInternalUnknown_GG6441JdYkA_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_QZ9YgTk_plus_yrE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("QZ9YgTk+yrE", libSceLibcInternalUnknown_QZ9YgTk_plus_yrE_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_bGuDd3kWVKQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bGuDd3kWVKQ", libSceLibcInternalUnknown_bGuDd3kWVKQ_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_f9LVyN8Ky8g_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("f9LVyN8Ky8g", libSceLibcInternalUnknown_f9LVyN8Ky8g_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_o1Ez0fsXvhI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("o1Ez0fsXvhI", libSceLibcInternalUnknown_o1Ez0fsXvhI_nid_no_patch);

int APS5_VABI libSceLibcInternalUnknown_wUqJ0psUjDo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wUqJ0psUjDo", libSceLibcInternalUnknown_wUqJ0psUjDo_nid_no_patch);

}
