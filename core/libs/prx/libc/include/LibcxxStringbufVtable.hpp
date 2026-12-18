#pragma once

#include "general/VabiMacros.hpp"
#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <cstddef>
#include <cstdint>

namespace GuestLocale {

struct StringbufMethods {
    void (APS5_VABI* destroy)(void* self);
    void (APS5_VABI* deleteObject)(void* self);
    void (APS5_VABI* imbue)(void* self, const void* locale);
    void* (APS5_VABI* setbuf)(void* self, char* buffer, std::int64_t count);
    LibcxxStreamPosition (APS5_VABI* seekoff)(void* self, std::int64_t offset, std::int32_t direction, std::uint32_t mode);
    LibcxxStreamPosition (APS5_VABI* seekpos)(void* self, LibcxxStreamPosition position, std::uint32_t mode);
    int (APS5_VABI* sync)(void* self);
    std::int64_t (APS5_VABI* showmanyc)(void* self);
    std::int64_t (APS5_VABI* xsgetn)(void* self, char* destination, std::int64_t count);
    int (APS5_VABI* underflow)(void* self);
    int (APS5_VABI* uflow)(void* self);
    int (APS5_VABI* pbackfail)(void* self, int character);
    std::int64_t (APS5_VABI* xsputn)(void* self, const char* source, std::int64_t count);
    int (APS5_VABI* overflow)(void* self, int character);
};

struct StringbufVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    StringbufMethods methods;
};

static_assert(offsetof(StringbufMethods, sync) == 0x30);
static_assert(offsetof(StringbufMethods, xsgetn) == 0x40);
static_assert(offsetof(StringbufMethods, underflow) == 0x48);
static_assert(offsetof(StringbufMethods, uflow) == 0x50);
static_assert(offsetof(StringbufMethods, pbackfail) == 0x58);
static_assert(offsetof(StringbufMethods, xsputn) == 0x60);
static_assert(offsetof(StringbufMethods, overflow) == 0x68);
static_assert(sizeof(StringbufMethods) == 0x70);
static_assert(offsetof(StringbufVtable, methods) == 0x10);
static_assert(sizeof(StringbufVtable) == 0x80);

}

extern "C" {

extern const GuestLocale::StringbufVtable _ZTVNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;

}
