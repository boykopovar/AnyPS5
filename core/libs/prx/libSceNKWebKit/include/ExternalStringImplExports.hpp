#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::ExternalStringImplRef APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(
    const char16_t* characters, unsigned length, NKWebKit::WtfAbi::ExternalStringFreeFunction* free);
NKWebKit::WtfAbi::ExternalStringImplRef APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(
    const unsigned char* characters, unsigned length, NKWebKit::WtfAbi::ExternalStringFreeFunction* free);

}
