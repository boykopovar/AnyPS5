#pragma once

#include "SceTypes.hpp"
#include <cstdint>

extern "C" {

bool APS5_VABI _ZN3JSC8JSBigInt6equalsEPS0_S1_(const void* left, const void* right);
bool APS5_VABI _ZN3JSC8JSBigInt13equalsToInt32Ei(const void* self, std::int32_t value);

}
