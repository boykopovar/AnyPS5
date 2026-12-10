#pragma once

#include "general/VabiMacros.hpp"
#include <array>
#include <cstddef>

namespace GuestLocale {

using IstringstreamDestructor = void (APS5_VABI*)(void*);

struct IstringstreamDestructors {
    IstringstreamDestructor complete;
    IstringstreamDestructor deleting;
};

struct IstringstreamSubVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    IstringstreamDestructors destructors;
};

struct IstringstreamVtable {
    std::ptrdiff_t iosOffset;
    IstringstreamSubVtable primary;
    std::ptrdiff_t iosVcallOffset;
    IstringstreamSubVtable secondary;
};

static_assert(offsetof(IstringstreamSubVtable, destructors) == 0x10);
static_assert(sizeof(IstringstreamSubVtable) == 0x20);
static_assert(offsetof(IstringstreamVtable, primary) == 0x08);
static_assert(offsetof(IstringstreamVtable, iosVcallOffset) == 0x28);
static_assert(offsetof(IstringstreamVtable, secondary) == 0x30);
static_assert(sizeof(IstringstreamVtable) == 0x50);

}

extern "C" {

extern const GuestLocale::IstringstreamVtable _ZTVNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
extern const std::array<const void*, 4> _ZTTNSt3__119basic_istringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;

}
