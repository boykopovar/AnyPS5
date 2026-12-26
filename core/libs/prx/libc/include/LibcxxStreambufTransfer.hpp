#pragma once

#include "general/VabiMacros.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <cstddef>
#include <cstdint>

struct LibcxxStreambuf;

struct LibcxxStreambufVtable {
    void (APS5_VABI* destroy)(LibcxxStreambuf*);
    void (APS5_VABI* deleteObject)(LibcxxStreambuf*);
    void (APS5_VABI* imbue)(void*, const void*);
    void* (APS5_VABI* setbuf)(void*, char*, std::int64_t);
    LibcxxStreamPosition (APS5_VABI* seekoff)(void*, std::int64_t, std::int32_t, std::uint32_t);
    LibcxxStreamPosition (APS5_VABI* seekpos)(void*, LibcxxStreamPosition, std::uint32_t);
    int (APS5_VABI* sync)(void*);
    std::int64_t (APS5_VABI* showmanyc)(void*);
    std::int64_t (APS5_VABI* xsgetn)(LibcxxStreambuf*, char*, std::int64_t);
    int (APS5_VABI* underflow)(void*);
    int (APS5_VABI* uflow)(LibcxxStreambuf*);
    int (APS5_VABI* pbackfail)(void*, int);
    std::int64_t (APS5_VABI* xsputn)(LibcxxStreambuf*, const char*, std::int64_t);
    int (APS5_VABI* overflow)(void*, int);
};

struct LibcxxStreambuf {
    const LibcxxStreambufVtable* vtable;
    GuestLocale::LibcxxLocale locale;
    char* getStart;
    char* getCurrent;
    char* getEnd;
    char* putStart;
    char* putCurrent;
    char* putEnd;
};

static_assert(sizeof(LibcxxStreambuf) == 64);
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

}
