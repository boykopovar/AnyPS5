#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WtfBitVector.hpp"
#include "prx/libSceNKWebKit/src/WtfDumpStreamAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfMetaAllocatorAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

extern "C" {

void APS5_VABI _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime);
void APS5_VABI _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime);
void APS5_VABI _ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE(const NKWebKit::WtfAbi::MetaAllocatorHandle* self, NKWebKit::WtfDumpAbi::PrintStream* out);
NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF6String24numberToStringFixedWidthEdj(double number, unsigned decimalPlaces);
void APS5_VABI _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(const WTF::BitVector* self, NKWebKit::WtfDumpAbi::PrintStream* out);
NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Object> APS5_VABI _ZNK3WTF9MediaTime12toJSONObjectEv(const WTF::MediaTime* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK3WTF9MediaTime12toJSONStringEv(const WTF::MediaTime* self);

}
