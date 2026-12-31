#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/MimeTypeCacheAbi.hpp"

extern "C" {

void APS5_VABI _ZN7WebCore13MIMETypeCacheC1Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
void APS5_VABI _ZN7WebCore13MIMETypeCacheC1ERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other);
void APS5_VABI _ZN7WebCore13MIMETypeCacheC2Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
void APS5_VABI _ZN7WebCore13MIMETypeCacheC2ERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other);
void APS5_VABI _ZN7WebCore13MIMETypeCacheD2Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
void APS5_VABI _ZN7WebCore13MIMETypeCacheD0Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
NKWebKit::MimeTypeCacheAbi::MimeTypeCache& APS5_VABI _ZN7WebCore13MIMETypeCacheaSERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other);
NKWebKit::MimeTypeCacheAbi::SupportsType APS5_VABI _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::String& mimeType);
NKWebKit::MimeTypeCacheAbi::TypeSet& APS5_VABI _ZN7WebCore13MIMETypeCache14supportedTypesEv(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
void APS5_VABI _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& newTypes);
bool APS5_VABI _ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::String& containerType);
bool APS5_VABI _ZNK7WebCore13MIMETypeCache7isEmptyEv(const NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self);
}
