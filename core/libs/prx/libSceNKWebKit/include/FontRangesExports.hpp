#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/FontRangesAbi.hpp"

extern "C" {

const WebCore::Font* APS5_VABI _ZNK7WebCore10FontRanges17fontForFirstRangeEv(const NKWebKit::WebCoreAbi::FontRanges* self);

}
