#pragma once

#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

namespace WebCore {

NKWebKit::WtfAbi::TextStream& DumpFloatSize(NKWebKit::WtfAbi::TextStream& stream, const FloatSize613& value);
NKWebKit::WtfAbi::TextStream& DumpFloatRect(NKWebKit::WtfAbi::TextStream& stream, const FloatRect613& value);

}  // namespace WebCore
