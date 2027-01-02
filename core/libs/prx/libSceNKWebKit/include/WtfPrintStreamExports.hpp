#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfPrintStream.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

#include <cstdint>

namespace NKWebKit::WtfDumpAbi {

enum class TypedArrayMode : std::uint32_t { FastTypedArray, OversizeTypedArray, WastefulTypedArray, DataViewMode };

}  // namespace NKWebKit::WtfDumpAbi

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);
void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(NKWebKit::WtfDumpAbi::PrintStream* self, const char* format, ...);
void APS5_VABI _ZN3WTF13dumpCharacterERNS_11PrintStreamEc(NKWebKit::WtfDumpAbi::PrintStream* out, char value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEN3JSC14TypedArrayModeE(NKWebKit::WtfDumpAbi::PrintStream* out, NKWebKit::WtfDumpAbi::TypedArrayMode mode);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(NKWebKit::WtfDumpAbi::PrintStream* out, const void* value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(NKWebKit::WtfDumpAbi::PrintStream* out, WTF::ClockType type);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEPKc(NKWebKit::WtfDumpAbi::PrintStream* out, const char* string);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(NKWebKit::WtfDumpAbi::PrintStream* out, const NKWebKit::WtfAbi::CString* string);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEa(NKWebKit::WtfDumpAbi::PrintStream* out, signed char value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEb(NKWebKit::WtfDumpAbi::PrintStream* out, bool value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEd(NKWebKit::WtfDumpAbi::PrintStream* out, double value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEf(NKWebKit::WtfDumpAbi::PrintStream* out, float value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEh(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned char value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEi(NKWebKit::WtfDumpAbi::PrintStream* out, int value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEj(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEl(NKWebKit::WtfDumpAbi::PrintStream* out, std::int64_t value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEm(NKWebKit::WtfDumpAbi::PrintStream* out, std::uint64_t value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEs(NKWebKit::WtfDumpAbi::PrintStream* out, short value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEt(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned short value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEx(NKWebKit::WtfDumpAbi::PrintStream* out, long long value);
void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEy(NKWebKit::WtfDumpAbi::PrintStream* out, unsigned long long value);
NKWebKit::WtfDumpAbi::ExpectedString APS5_VABI _ZN3WTF17StringPrintStream11tryToStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStream5resetEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag(NKWebKit::WtfDumpAbi::StringPrintStream* self, const char* format, VaList* arguments);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF17StringPrintStream8toStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
NKWebKit::WtfAbi::CString APS5_VABI _ZN3WTF17StringPrintStream9toCStringEv(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamC1Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamC2Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD0Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD1Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);
void APS5_VABI _ZN3WTF17StringPrintStreamD2Ev(NKWebKit::WtfDumpAbi::StringPrintStream* self);

}
