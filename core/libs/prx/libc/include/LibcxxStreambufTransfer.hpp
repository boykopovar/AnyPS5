#pragma once

#include "general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

struct LibcxxStreambuf;

struct LibcxxStreambufVtable {
    std::uintptr_t beforeUnderflow[9];
    int (APS5_VABI* underflow)(LibcxxStreambuf*);
    int (APS5_VABI* uflow)(LibcxxStreambuf*);
    std::uintptr_t beforeOverflow[2];
    int (APS5_VABI* overflow)(LibcxxStreambuf*, int);
};

struct LibcxxStreambuf {
    const LibcxxStreambufVtable* vtable;
    void* locale;
    char* getStart;
    char* getCurrent;
    char* getEnd;
    char* putStart;
    char* putCurrent;
    char* putEnd;
};

static_assert(sizeof(LibcxxStreambuf) == 64);
static_assert(offsetof(LibcxxStreambuf, getCurrent) == 0x18);
static_assert(offsetof(LibcxxStreambuf, getEnd) == 0x20);
static_assert(offsetof(LibcxxStreambuf, putCurrent) == 0x30);
static_assert(offsetof(LibcxxStreambuf, putEnd) == 0x38);
static_assert(offsetof(LibcxxStreambufVtable, underflow) == 0x48);
static_assert(offsetof(LibcxxStreambufVtable, uflow) == 0x50);
static_assert(offsetof(LibcxxStreambufVtable, overflow) == 0x68);

extern "C" {

int APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(LibcxxStreambuf* self);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(LibcxxStreambuf* self, char* destination, std::int64_t count);
std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(LibcxxStreambuf* self, const char* source, std::int64_t count);

}
