#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/PathAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"

#include <cstddef>

extern "C" {

void APS5_VABI _ZN7WebCore4PathC1Ev(NKWebKit::WebCoreAbi::Path* self);
void APS5_VABI _ZN7WebCore4PathC2Ev(NKWebKit::WebCoreAbi::Path* self);
void APS5_VABI _ZN7WebCore4PathC1EOS0_(NKWebKit::WebCoreAbi::Path* self, NKWebKit::WebCoreAbi::Path& other);
void APS5_VABI _ZN7WebCore4PathC2EOS0_(NKWebKit::WebCoreAbi::Path* self, NKWebKit::WebCoreAbi::Path& other);
void APS5_VABI _ZN7WebCore4PathC1ERKS0_(NKWebKit::WebCoreAbi::Path* self, const NKWebKit::WebCoreAbi::Path& other);
void APS5_VABI _ZN7WebCore4PathC2ERKS0_(NKWebKit::WebCoreAbi::Path* self, const NKWebKit::WebCoreAbi::Path& other);
void APS5_VABI _ZN7WebCore4PathD1Ev(NKWebKit::WebCoreAbi::Path* self);
void APS5_VABI _ZN7WebCore4PathD2Ev(NKWebKit::WebCoreAbi::Path* self);
NKWebKit::WebCoreAbi::Path* APS5_VABI _ZN7WebCore4PathaSEOS0_(NKWebKit::WebCoreAbi::Path* self, NKWebKit::WebCoreAbi::Path& other);
NKWebKit::WebCoreAbi::Path* APS5_VABI _ZN7WebCore4PathaSERKS0_(NKWebKit::WebCoreAbi::Path* self, const NKWebKit::WebCoreAbi::Path& other);
void APS5_VABI _ZN7WebCore4Path5clearEv(NKWebKit::WebCoreAbi::Path* self);
bool APS5_VABI _ZNK7WebCore4Path6isNullEv(const NKWebKit::WebCoreAbi::Path* self);
std::size_t APS5_VABI _ZNK7WebCore4Path12elementCountEv(const NKWebKit::WebCoreAbi::Path* self);
void APS5_VABI _ZNK7WebCore4Path5applyERKN3WTF8FunctionIFvRKNS_11PathElementEEEE(const NKWebKit::WebCoreAbi::Path* self, const NKWebKit::WebCoreAbi::PathFunction& function);
void APS5_VABI _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatPoint& controlPoint1, const WebCore::FloatPoint& controlPoint2, const WebCore::FloatPoint& endPoint);
void APS5_VABI _ZN7WebCore4Path6moveToERKNS_10FloatPointE(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatPoint& point);
void APS5_VABI _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatPoint& point);
void APS5_VABI _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatPoint& controlPoint, const WebCore::FloatPoint& endPoint);
void APS5_VABI _ZN7WebCore4Path12closeSubpathEv(NKWebKit::WebCoreAbi::Path* self);
void APS5_VABI _ZN7WebCore4Path14addRoundedRectERKNS_9FloatRectERKNS_9FloatSizeENS0_19RoundedRectStrategyE(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatRect613& rect, const WebCore::FloatSize613& size, std::uint8_t strategy);
void APS5_VABI _ZN7WebCore4Path14addRoundedRectERKNS_16FloatRoundedRectENS0_19RoundedRectStrategyE(NKWebKit::WebCoreAbi::Path* self, const WebCore::FloatRoundedRect613& rounded, std::uint8_t strategy);
WebCore::FloatRect613 APS5_VABI _ZNK7WebCore4Path16fastBoundingRectEv(const NKWebKit::WebCoreAbi::Path* self);
}
