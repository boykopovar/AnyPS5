#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cstddef>

extern "C" {

void APS5_VABI sceLibcInternalNumpunctInit_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault);
void APS5_VABI sceLibcInternalNumpunctConstructFromLocinfo_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault);
void APS5_VABI sceLibcInternalNumpunctConstructComplete_nid_no_patch(GuestLocale::NumpunctFacet* self, std::size_t references);
void APS5_VABI sceLibcInternalNumpunctConstructNamed_nid_no_patch(GuestLocale::NumpunctFacet* self, const char* name, std::size_t references, bool isDefault);
void APS5_VABI sceLibcInternalNumpunctConstructBase_nid_no_patch(GuestLocale::NumpunctFacet* self, std::size_t references);
void APS5_VABI sceLibcInternalNumpunctDestroyComplete_nid_no_patch(GuestLocale::NumpunctFacet* self);
void APS5_VABI sceLibcInternalNumpunctDestroyBase_nid_no_patch(GuestLocale::NumpunctFacet* self);
void APS5_VABI sceLibcInternalNumpunctDelete_nid_no_patch(GuestLocale::NumpunctFacet* self);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs);
int APS5_VABI _ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(const char* first, const char* second);
void APS5_VABI _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(void* locale);

}
