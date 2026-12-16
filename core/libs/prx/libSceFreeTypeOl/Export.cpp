#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include <cstddef>
#include <cstdint>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wbyY8kfNfaI", sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("NLA7bmDS1jc", sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("xcJCXHqBrjE", sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("6zDeyzjWz-8", sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+bRRhPeBqZI", sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("q7kTOFaQrW4", sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("SKUldaN3e2A", sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("xtb9fOR6ilA", sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("6z2P2V2XCiI", sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Tzm-z36UYKg", sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("M94SjXo-UVA", sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Ns9a-LjOcDw", sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch);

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

}
