#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

struct UFieldPositionIterator;

extern "C" {

std::int32_t APS5_VABI ufieldpositer_next_nid_postfix(UFieldPositionIterator*, std::int32_t*, std::int32_t*);
void APS5_VABI ufieldpositer_close_nid_postfix(UFieldPositionIterator*);
UFieldPositionIterator* APS5_VABI ufieldpositer_open_nid_postfix(std::int32_t*);

}
