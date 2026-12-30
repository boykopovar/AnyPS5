#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace WebCore {
struct SerializedScriptValue;
}

extern "C" NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore21SerializedScriptValue8toStringEv(WebCore::SerializedScriptValue* self);
