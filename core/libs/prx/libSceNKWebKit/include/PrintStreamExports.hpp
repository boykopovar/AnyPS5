#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfDumpStreamAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);
void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);

}
