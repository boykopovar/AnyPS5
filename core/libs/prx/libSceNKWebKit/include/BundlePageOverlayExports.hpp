#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

struct OpaqueWKBundlePageOverlay;

extern "C" {

float APS5_VABI WKBundlePageOverlayFractionFadedIn(const OpaqueWKBundlePageOverlay* overlay);

}
