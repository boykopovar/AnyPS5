#pragma once

#include "general/VabiMacros.hpp"
#include <array>
#include <cstddef>

namespace GuestLocale {

using OstringstreamDestructor = void (APS5_VABI*)(void*);

struct OstringstreamDestructors {
    OstringstreamDestructor complete;
    OstringstreamDestructor deleting;
};

struct OstringstreamSubVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    OstringstreamDestructors destructors;
};

struct OstringstreamVtable {
    std::ptrdiff_t iosOffset;
    OstringstreamSubVtable primary;
    std::ptrdiff_t iosVcallOffset;
    OstringstreamSubVtable secondary;
};

static_assert(offsetof(OstringstreamSubVtable, destructors) == 0x10);
static_assert(sizeof(OstringstreamSubVtable) == 0x20);
static_assert(offsetof(OstringstreamVtable, primary) == 0x08);
static_assert(offsetof(OstringstreamVtable, iosVcallOffset) == 0x28);
static_assert(offsetof(OstringstreamVtable, secondary) == 0x30);
static_assert(sizeof(OstringstreamVtable) == 0x50);

}

extern "C" {

extern const GuestLocale::OstringstreamVtable _ZTVNSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
extern const std::array<const void*, 4> _ZTTNSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;

}
