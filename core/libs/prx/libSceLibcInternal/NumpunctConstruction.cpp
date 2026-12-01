#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

void APS5_VABI sceLibcInternalNumpunctInit_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault) {
    NumpunctInit_nid_no_patch(self, locinfo, isDefault);
}
APS5_EXPORT("1LvbNeZZJ-o", sceLibcInternalNumpunctInit_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctConstructFromLocinfo_nid_no_patch(GuestLocale::NumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault) {
    NumpunctConstructFromLocinfo_nid_no_patch(self, locinfo, references, isDefault);
}
APS5_EXPORT("CDm+TUClE7E", sceLibcInternalNumpunctConstructFromLocinfo_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctConstructComplete_nid_no_patch(GuestLocale::NumpunctFacet* self, std::size_t references) {
    NumpunctConstruct_nid_no_patch(self, references);
}
APS5_EXPORT("TEtyeXjcZ0w", sceLibcInternalNumpunctConstructComplete_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctConstructNamed_nid_no_patch(GuestLocale::NumpunctFacet* self, const char* name, std::size_t references, bool isDefault) {
    NumpunctConstructNamed_nid_no_patch(self, name, references, isDefault);
}
APS5_EXPORT("yIn4l8OO1zA", sceLibcInternalNumpunctConstructNamed_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctConstructBase_nid_no_patch(GuestLocale::NumpunctFacet* self, std::size_t references) {
    NumpunctConstruct_nid_no_patch(self, references);
}
APS5_EXPORT("1eVdDzPtzD4", sceLibcInternalNumpunctConstructBase_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctDestroyComplete_nid_no_patch(GuestLocale::NumpunctFacet* self) {
    _ZNSt8numpunctIcED1Ev_nid_postfix(self);
}
APS5_EXPORT("qEob3o53s2M", sceLibcInternalNumpunctDestroyComplete_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctDestroyBase_nid_no_patch(GuestLocale::NumpunctFacet* self) {
    NumpunctDestroy_nid_no_patch(self);
}
APS5_EXPORT("xFva4yxsVW8", sceLibcInternalNumpunctDestroyBase_nid_no_patch);

void APS5_VABI sceLibcInternalNumpunctDelete_nid_no_patch(GuestLocale::NumpunctFacet* self) {
    NumpunctDelete_nid_no_patch(self);
}
APS5_EXPORT("Lf6h5krl2fA", sceLibcInternalNumpunctDelete_nid_no_patch);

}
