#include "prx/libSceLibcInternal/include/StreamDestructors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

constexpr std::ptrdiff_t VirtualOffsetSlot = -24;

char* AddVirtualOffset(void* object, const char* function) {
    if (object == nullptr) GuestFault_nid_no_patch(function);
    const char* vtable = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtable, object, sizeof(vtable))) GuestFault_nid_no_patch(function);
    if (vtable == nullptr) GuestFault_nid_no_patch(function);
    std::ptrdiff_t offset = 0;
    if (!GuestCopyIn_nid_no_patch(&offset, vtable + VirtualOffsetSlot, sizeof(offset))) GuestFault_nid_no_patch(function);
    return static_cast<char*>(object) + offset;
}

void DestroyStream(void* stream, const char* function) {
    _ZNSt8ios_baseD2Ev_nid_postfix(reinterpret_cast<GuestLocale::IosBase*>(AddVirtualOffset(stream, function)));
}

void DeleteStream(void* stream, const char* function) {
    DestroyStream(stream, function);
    _ZdlPv_nid_no_patch(stream);
}

}

extern "C" {

void APS5_VABI sceLibcInternalIstreamCompleteDestructor_nid_no_patch(void* self) {
    DestroyStream(self, __func__);
}
APS5_EXPORT("tJU-ttrsXsk", sceLibcInternalIstreamCompleteDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalIstreamDeletingDestructor_nid_no_patch(void* self) {
    DeleteStream(self, __func__);
}
APS5_EXPORT("6ZDv6ZusiFg", sceLibcInternalIstreamDeletingDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalIstreamCompleteDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalIstreamCompleteDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("+Uuj++A+I14", sceLibcInternalIstreamCompleteDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalIstreamDeletingDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalIstreamDeletingDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("0bGGr4zLE3w", sceLibcInternalIstreamDeletingDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalOstreamCompleteDestructor_nid_no_patch(void* self) {
    DestroyStream(self, __func__);
}
APS5_EXPORT("HpCeP12cuNY", sceLibcInternalOstreamCompleteDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalOstreamDeletingDestructor_nid_no_patch(void* self) {
    DeleteStream(self, __func__);
}
APS5_EXPORT("lTTrDj5OIwQ", sceLibcInternalOstreamDeletingDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalOstreamCompleteDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalOstreamCompleteDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("kvqg376KsJo", sceLibcInternalOstreamCompleteDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalOstreamDeletingDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalOstreamDeletingDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("QJJ-4Dgm8YQ", sceLibcInternalOstreamDeletingDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalWideIstreamCompleteDestructor_nid_no_patch(void* self) {
    DestroyStream(self, __func__);
}
APS5_EXPORT("RP7ijkGGx50", sceLibcInternalWideIstreamCompleteDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalWideIstreamDeletingDestructor_nid_no_patch(void* self) {
    DeleteStream(self, __func__);
}
APS5_EXPORT("StJaKYTRdUE", sceLibcInternalWideIstreamDeletingDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalWideIstreamCompleteDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalWideIstreamCompleteDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("q05IXuNA2NE", sceLibcInternalWideIstreamCompleteDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalWideIstreamDeletingDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalWideIstreamDeletingDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("izmoTISVoF8", sceLibcInternalWideIstreamDeletingDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalWideOstreamCompleteDestructor_nid_no_patch(void* self) {
    DestroyStream(self, __func__);
}
APS5_EXPORT("EYZJsnX58DE", sceLibcInternalWideOstreamCompleteDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalWideOstreamDeletingDestructor_nid_no_patch(void* self) {
    DeleteStream(self, __func__);
}
APS5_EXPORT("7VRfkz22vPk", sceLibcInternalWideOstreamDeletingDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalWideOstreamCompleteDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalWideOstreamCompleteDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("HSkPyRyFFHQ", sceLibcInternalWideOstreamCompleteDestructorThunk_nid_no_patch);

void APS5_VABI sceLibcInternalWideOstreamDeletingDestructorThunk_nid_no_patch(void* self) {
    sceLibcInternalWideOstreamDeletingDestructor_nid_no_patch(AddVirtualOffset(self, __func__));
}
APS5_EXPORT("0j1jspKbuFk", sceLibcInternalWideOstreamDeletingDestructorThunk_nid_no_patch);

}
