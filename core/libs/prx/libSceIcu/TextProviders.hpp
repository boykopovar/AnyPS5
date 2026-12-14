#pragma once
#include "prx/libSceIcu/UTextAccess.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {

UText* APS5_VABI utext_openConstUnicodeString_nid_postfix(UText* text, const void* string, std::int32_t* status);

}
