#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringPrintStreamAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF17StringPrintStreamC1Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamC2Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD0Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD1Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD2Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag(NKWebKit::WtfDumpAbi::StringPrintStream* self, const char* format, VaList* arguments);
NKWebKit::WtfAbi::CString APS5_VABI _ZN3WTF17StringPrintStream9toCStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStream5resetEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
NKWebKit::WtfAbi::ExpectedString APS5_VABI _ZN3WTF17StringPrintStream11tryToStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF17StringPrintStream8toStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);

}
