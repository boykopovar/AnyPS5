#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::PalAbi {

struct KillRing {
    char empty;
};

static_assert(sizeof(KillRing) == 1);

}  // namespace NKWebKit::PalAbi

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZN3PAL8KillRing4yankEv(NKWebKit::PalAbi::KillRing* self);

}
