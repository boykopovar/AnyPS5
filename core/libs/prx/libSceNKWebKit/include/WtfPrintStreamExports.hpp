#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfDumpStreamAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);
void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEPKc(NKWebKit::WtfDumpAbi::PrintStream* out, const char* string);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(NKWebKit::WtfDumpAbi::PrintStream* out, const NKWebKit::WtfAbi::CString* string);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(NKWebKit::WtfDumpAbi::PrintStream* out, const NKWebKit::WtfAbi::String* string);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEb(NKWebKit::WtfDumpAbi::PrintStream* out, bool value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEi(NKWebKit::WtfDumpAbi::PrintStream* out, int value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEj(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEa(NKWebKit::WtfDumpAbi::PrintStream* out, signed char value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEh(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned char value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEs(NKWebKit::WtfDumpAbi::PrintStream* out, short value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEt(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned short value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEl(NKWebKit::WtfDumpAbi::PrintStream* out, std::int64_t value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEm(NKWebKit::WtfDumpAbi::PrintStream* out, std::uint64_t value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEx(NKWebKit::WtfDumpAbi::PrintStream* out, long long value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEy(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned long long value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEd(NKWebKit::WtfDumpAbi::PrintStream* out, double value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEf(NKWebKit::WtfDumpAbi::PrintStream* out, float value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(NKWebKit::WtfDumpAbi::PrintStream* out, NKWebKit::WtfDumpAbi::RawPointer value);
void APS5_VABI _ZN3WTF13dumpCharacterERNS_11PrintStreamEc(NKWebKit::WtfDumpAbi::PrintStream* out, char value);

}
