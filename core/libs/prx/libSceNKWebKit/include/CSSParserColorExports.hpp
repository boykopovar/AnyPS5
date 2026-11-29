#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

extern "C" {

WebCore::Color* APS5_VABI _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(
    WebCore::Color* result, const NKWebKit::WtfAbi::String* string, bool strict);

}
