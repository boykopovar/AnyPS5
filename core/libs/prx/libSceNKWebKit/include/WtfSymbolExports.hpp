#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfSymbolAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIDsEE(NKWebKit::WtfAbi::StringBuffer* buffer);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE(NKWebKit::WtfAbi::StringBuffer* buffer);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(const char16_t* characters, unsigned length, NKWebKit::WtfAbi::ExternalStringFreeFunction* free);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(const unsigned char* characters, unsigned length, NKWebKit::WtfAbi::ExternalStringFreeFunction* free);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF10SymbolImpl16createNullSymbolEv();
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF10SymbolImpl6createERNS_10StringImplE(NKWebKit::WtfAbi::StringImpl* rep);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF17PrivateSymbolImpl6createERNS_10StringImplE(NKWebKit::WtfAbi::StringImpl* rep);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(NKWebKit::WtfAbi::SymbolRegistry* self, const NKWebKit::WtfAbi::String* rep);
void APS5_VABI _ZN3WTF14SymbolRegistryD1Ev(NKWebKit::WtfAbi::SymbolRegistry* self);
void APS5_VABI _ZN3WTF14SymbolRegistryD2Ev(NKWebKit::WtfAbi::SymbolRegistry* self);

}
