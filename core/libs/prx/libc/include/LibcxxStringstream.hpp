#pragma once

#include "prx/libc/include/LibcxxStreamVtables.hpp"

namespace GuestLocale {

struct StringstreamVtable {
    std::ptrdiff_t primaryIosOffset;
    SimpleStreamVtable primary;
    std::ptrdiff_t ostreamIosOffset;
    SimpleStreamVtable ostream;
    std::ptrdiff_t iosVcallOffset;
    SimpleStreamVtable ios;
};

static_assert(sizeof(StringstreamVtable) == 0x78);
static_assert(offsetof(StringstreamVtable, primary) == 0x08);
static_assert(offsetof(StringstreamVtable, ostream) == 0x30);
static_assert(offsetof(StringstreamVtable, ios) == 0x58);

}

extern "C" {

extern const GuestLocale::StringstreamVtable _ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
extern const std::array<const void*, 10> _ZTTNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<1> _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<2> libcxxIostreamType_nid_no_patch;
extern const LibcException::TypeRecord libcxxStringstreamType_nid_no_patch;

}
