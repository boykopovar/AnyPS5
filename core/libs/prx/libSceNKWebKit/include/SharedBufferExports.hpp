#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/SharedBufferAbi.hpp"

#include <cstdint>

extern "C" {

const std::uint8_t* APS5_VABI _ZNK7WebCore12SharedBuffer4dataEv(const NKWebKit::SharedBufferAbi::SharedBuffer* self);

}
