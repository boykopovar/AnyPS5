#pragma once

#include "general/VabiMacros.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <cstddef>
#include <cstdint>

namespace LibcException {
struct ClassTypeRecord;
}

template <typename TChar>
struct LibcxxBasicStreambuf;

template <typename TChar>
struct LibcxxBasicStreambufVtable {
    void (APS5_VABI* destroy)(LibcxxBasicStreambuf<TChar>*);
    void (APS5_VABI* deleteObject)(LibcxxBasicStreambuf<TChar>*);
    void (APS5_VABI* imbue)(void*, const void*);
    void* (APS5_VABI* setbuf)(void*, TChar*, std::int64_t);
    LibcxxStreamPosition (APS5_VABI* seekoff)(void*, std::int64_t, std::int32_t, std::uint32_t);
    LibcxxStreamPosition (APS5_VABI* seekpos)(void*, LibcxxStreamPosition, std::uint32_t);
    int (APS5_VABI* sync)(void*);
    std::int64_t (APS5_VABI* showmanyc)(void*);
    std::int64_t (APS5_VABI* xsgetn)(LibcxxBasicStreambuf<TChar>*, TChar*, std::int64_t);
    int (APS5_VABI* underflow)(void*);
    int (APS5_VABI* uflow)(LibcxxBasicStreambuf<TChar>*);
    int (APS5_VABI* pbackfail)(void*, int);
    std::int64_t (APS5_VABI* xsputn)(LibcxxBasicStreambuf<TChar>*, const TChar*, std::int64_t);
    int (APS5_VABI* overflow)(void*, int);
};

template <typename TChar>
struct LibcxxBasicStreambuf {
    const LibcxxBasicStreambufVtable<TChar>* vtable;
    GuestLocale::LibcxxLocale locale;
    TChar* getStart;
    TChar* getCurrent;
    TChar* getEnd;
    TChar* putStart;
    TChar* putCurrent;
    TChar* putEnd;
};

using LibcxxStreambufVtable = LibcxxBasicStreambufVtable<char>;
using LibcxxStreambuf = LibcxxBasicStreambuf<char>;
using LibcxxWideStreambufVtable = LibcxxBasicStreambufVtable<char16_t>;
using LibcxxWideStreambuf = LibcxxBasicStreambuf<char16_t>;

static_assert(sizeof(LibcxxStreambuf) == 64 && sizeof(LibcxxWideStreambuf) == 64);
static_assert(offsetof(LibcxxStreambuf, vtable) == 0x00);
static_assert(offsetof(LibcxxStreambuf, locale) == 0x08);
static_assert(offsetof(LibcxxStreambuf, getStart) == 0x10);
static_assert(offsetof(LibcxxStreambuf, getCurrent) == 0x18);
static_assert(offsetof(LibcxxStreambuf, getEnd) == 0x20);
static_assert(offsetof(LibcxxStreambuf, putStart) == 0x28);
static_assert(offsetof(LibcxxStreambuf, putCurrent) == 0x30);
static_assert(offsetof(LibcxxStreambuf, putEnd) == 0x38);
static_assert(offsetof(LibcxxStreambufVtable, underflow) == 0x48);
static_assert(offsetof(LibcxxStreambufVtable, uflow) == 0x50);
static_assert(offsetof(LibcxxStreambufVtable, overflow) == 0x68);

extern "C" {

void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(LibcxxStreambuf* self);
void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(LibcxxStreambuf* self);
int APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(LibcxxStreambuf* self);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(LibcxxStreambuf* self, char* destination, std::int64_t count);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(LibcxxStreambuf* self, const char* source, std::int64_t count);
void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4swapERS3__nid_postfix(LibcxxStreambuf* self, LibcxxStreambuf* other);

extern const LibcException::ClassTypeRecord _ZTINSt3__115basic_streambufIwNS_11char_traitsIwEEEE_nid_postfix;
void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(LibcxxWideStreambuf* self);
void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix(LibcxxWideStreambuf* self);
void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE4swapERS3__nid_postfix(LibcxxWideStreambuf* self, LibcxxWideStreambuf* other);
void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5imbueERKNS_6localeE_nid_postfix(void* self, const void* locale);
void* APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6setbufEPwl_nid_postfix(void* self, char16_t* buffer, std::int64_t count);
int APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE4syncEv_nid_postfix(void* self);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE9showmanycEv_nid_postfix(void* self);
int APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix(LibcxxWideStreambuf* self);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsgetnEPwl_nid_postfix(LibcxxWideStreambuf* self, char16_t* destination, std::int64_t count);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsputnEPKwl_nid_postfix(LibcxxWideStreambuf* self, const char16_t* source, std::int64_t count);

}
