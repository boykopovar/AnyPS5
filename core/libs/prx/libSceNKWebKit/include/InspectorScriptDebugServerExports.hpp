#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/InspectorScriptDebugServerAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector17ScriptDebugServer23removeBreakpointActionsEm(NKWebKit::InspectorAbi::ScriptDebugServer* self, std::size_t breakpoint);

}
