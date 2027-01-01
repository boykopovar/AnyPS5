#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include <cstddef>
#include <cstdint>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI FT_Attach_Stream_nid_postfix(FreeType::GuestFaceRec* face, const FreeType::GuestOpenArgs* parameters) {
    return FreeTypeAttachStream_nid_no_patch(face, parameters);
}

int APS5_VABI sceFreeTypeOlClassicKernValidate_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** ckernTable) {
    return FreeTypeClassicKernValidate_nid_no_patch(face, validationFlags, ckernTable);
}
APS5_EXPORT("pO0sA7m+UKY", sceFreeTypeOlClassicKernValidate_nid_no_patch);

void APS5_VABI sceFreeTypeOlClassicKernFree_nid_no_patch(FreeType::GuestFaceRec* face, const std::uint8_t* table) {
    FreeTypeClassicKernFree_nid_no_patch(face, table);
}
APS5_EXPORT("exDiYq9Q1GM", sceFreeTypeOlClassicKernFree_nid_no_patch);

int APS5_VABI sceFreeTypeOlDoneMemory_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UTumVjeIQtg", sceFreeTypeOlDoneMemory_nid_no_patch);

int APS5_VABI sceFreeTypeOlGetModuleInterface_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("5NYsP564wwY", sceFreeTypeOlGetModuleInterface_nid_no_patch);

int APS5_VABI sceFreeTypeOlStubSetCharSizes_nid_no_patch(FreeType::GuestSizeRec* size, std::int64_t width, std::int64_t height,
                                                         std::uint32_t horiResolution, std::uint32_t vertResolution) {
    return FreeTypeStubSetCharSizes_nid_no_patch(size, width, height, horiResolution, vertResolution);
}
APS5_EXPORT("dGrmvw2Y1qA", sceFreeTypeOlStubSetCharSizes_nid_no_patch);

int APS5_VABI sceFreeTypeOlStubSetPixelSizes_nid_no_patch(FreeType::GuestSizeRec* size, std::uint32_t width, std::uint32_t height) {
    return FreeTypeStubSetPixelSizes_nid_no_patch(size, width, height);
}
APS5_EXPORT("-gdRfP6ZTys", sceFreeTypeOlStubSetPixelSizes_nid_no_patch);

}
