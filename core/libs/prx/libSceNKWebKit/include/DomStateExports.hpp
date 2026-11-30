#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void* APS5_VABI _ZNK7WebCore4Node13ownerDocumentEv(const void* self);
void* APS5_VABI _ZNK7WebCore9DOMWindow8documentEv(const void* self);
void APS5_VABI _ZN7WebCore26ContextDestructionObserver16contextDestroyedEv(void* self);
void APS5_VABI _ZN7WebCore12NamedNodeMap3refEv(void* self);
void APS5_VABI _ZN7WebCore27CSSComputedStyleDeclaration3refEv(void* self);
void* APS5_VABI _ZN7WebCore7CSSRule10setCssTextERKN3WTF6StringE(void* result, void*, const void*);
int APS5_VABI _ZNK7WebCore17MouseRelatedEvent1xEv(const void* self);
int APS5_VABI _ZNK7WebCore17MouseRelatedEvent1yEv(const void* self);
bool APS5_VABI _ZNK7WebCore11MessagePort18isLocallyReachableEv(const void* self);
void* APS5_VABI _ZNK7WebCore24CachedResourceHandleBase3getEv(const void* self);
bool APS5_VABI _ZNK7WebCore24CachedResourceHandleBasentEv(const void* self);
std::int64_t APS5_VABI _ZNK7WebCore24CachedResourceHandleBasecvMS0_PNS_14CachedResourceEEv(const void* self);
bool APS5_VABI _ZNK7WebCore25BackForwardItemIdentifier7isValidEv(const void* self);
void APS5_VABI _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_(void* self, const void* start, const void* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_(void* self, void* start, void* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_(void* self, const void* start, const void* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_(void* self, void* start, void* end);

}
