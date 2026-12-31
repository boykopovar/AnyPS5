#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/RegionExports.hpp"

extern "C" {

WebCore::DefaultFilterOperation** APS5_VABI _ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE(WebCore::DefaultFilterOperation** result, std::uint32_t representedType);
void APS5_VABI _ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE(WebCore::DefaultFilterOperation* self, std::uint32_t representedType);
void APS5_VABI _ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE(WebCore::DefaultFilterOperation* self, std::uint32_t representedType);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb(WebCore::FilterOperation** result, WebCore::InvertLightnessFilterOperation* self, const WebCore::FilterOperation* from, double progress, bool blendToPassthrough);
bool APS5_VABI _ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(const WebCore::InvertLightnessFilterOperation* self, WebCore::SRGBA<float>& color);
bool APS5_VABI _ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(const WebCore::InvertLightnessFilterOperation* self, WebCore::SRGBA<float>& color);
WebCore::FilterOperation** APS5_VABI _ZNK7WebCore22DefaultFilterOperation5cloneEv(WebCore::FilterOperation** result, const WebCore::FilterOperation* self);
bool APS5_VABI _ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE(const WebCore::FilterOperation* self, const WebCore::FilterOperation& other);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore30InvertLightnessFilterOperation6createEv(WebCore::FilterOperation** result);
void APS5_VABI _ZN7WebCore30InvertLightnessFilterOperationC1Ev(WebCore::FilterOperation* self);
void APS5_VABI _ZN7WebCore30InvertLightnessFilterOperationC2Ev(WebCore::FilterOperation* self);
WebCore::FilterOperation** APS5_VABI _ZNK7WebCore30InvertLightnessFilterOperation5cloneEv(WebCore::FilterOperation** result, const WebCore::FilterOperation* self);
bool APS5_VABI _ZNK7WebCore30InvertLightnessFilterOperationeqERKNS_15FilterOperationE(const WebCore::FilterOperation* self, const WebCore::FilterOperation& other);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore19BlurFilterOperation6createENS_6LengthE(WebCore::FilterOperation** result, WebCore::Length& stdDeviation);
void APS5_VABI _ZN7WebCore19BlurFilterOperationC1ENS_6LengthE(WebCore::FilterOperation* self, WebCore::Length& stdDeviation);
void APS5_VABI _ZN7WebCore19BlurFilterOperationC2ENS_6LengthE(WebCore::FilterOperation* self, WebCore::Length& stdDeviation);
void APS5_VABI _ZN7WebCore19BlurFilterOperationD0Ev(WebCore::FilterOperation* self);
void APS5_VABI _ZN7WebCore19BlurFilterOperationD1Ev(WebCore::FilterOperation* self);
void APS5_VABI _ZN7WebCore19BlurFilterOperationD2Ev(WebCore::FilterOperation* self);
WebCore::FilterOperation** APS5_VABI _ZNK7WebCore19BlurFilterOperation5cloneEv(WebCore::FilterOperation** result, const WebCore::FilterOperation* self);
bool APS5_VABI _ZNK7WebCore19BlurFilterOperationeqERKNS_15FilterOperationE(const WebCore::FilterOperation* self, const WebCore::FilterOperation& other);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(WebCore::FilterOperation** result, WebCore::FilterOperation* self, const WebCore::FilterOperation* from, double progress, bool blendToPassthrough);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE(WebCore::FilterOperation** result, const WebCore::IntPoint& location, int stdDeviation, const WebCore::Color& color);
void APS5_VABI _ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE(WebCore::FilterOperation* self, const WebCore::IntPoint& location, int stdDeviation, const WebCore::Color& color);
void APS5_VABI _ZN7WebCore25DropShadowFilterOperationC2ERKNS_8IntPointEiRKNS_5ColorE(WebCore::FilterOperation* self, const WebCore::IntPoint& location, int stdDeviation, const WebCore::Color& color);
void APS5_VABI _ZN7WebCore25DropShadowFilterOperationD0Ev(WebCore::FilterOperation* self);
void APS5_VABI _ZN7WebCore25DropShadowFilterOperationD1Ev(WebCore::FilterOperation* self);
void APS5_VABI _ZN7WebCore25DropShadowFilterOperationD2Ev(WebCore::FilterOperation* self);
WebCore::FilterOperation** APS5_VABI _ZNK7WebCore25DropShadowFilterOperation5cloneEv(WebCore::FilterOperation** result, const WebCore::FilterOperation* self);
bool APS5_VABI _ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE(const WebCore::FilterOperation* self, const WebCore::FilterOperation& other);
WebCore::FilterOperation** APS5_VABI _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(WebCore::FilterOperation** result, WebCore::FilterOperation* self, const WebCore::FilterOperation* from, double progress, bool blendToPassthrough);

}
